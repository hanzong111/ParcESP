// SPDX-License-Identifier: Apache-2.0
#include "app_config.h"
#include "app_display.h"
#include "app_session.h"
#include "app_ui.h"
#include "app_wifi.h"
#include "esp_iris.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "iris_ota_support.h"
#include "iris_screen_mirror.h"
#include "mbedtls/platform_util.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "ui_bundle.h"

static const char *TAG = "parc";

#define UI_CREATE_ATTEMPTS 5
#define UI_CREATE_RETRY_MS 300

/* Backend address and station ID: `idf.py menuconfig` → ParcESP (main/Kconfig.projbuild). */

/* The composition root retains owned handles, never controller internals. */
static struct {
    esp_gsp_handle_t ui;
    app_ui_handle_t controller;
    app_session_handle_t session;
} application;

void app_main(void)
{
    ESP_ERROR_CHECK_WITHOUT_ABORT(esp_iris_boot_probe());
    ESP_ERROR_CHECK(nvs_flash_init());
    /* Recovery must remain reachable even when the UI bundle cannot be loaded. */
    iris_ota_support_start();

    /* Provision shared credentials in Vibe Mode; consume them through app_config.
     * This example reads saved configuration. Networking owns connection policy. */
    app_config_wifi_t wifi;
    const esp_err_t wifi_err = app_config_load_wifi(&wifi);
    if (wifi_err == ESP_OK) {
        ESP_LOGI(TAG, "Shared Wi-Fi configuration available");
        /* Connects in the background; app_session shows "offline" until it is up. */
        const esp_err_t start_err = app_wifi_start(&wifi);
        if (start_err != ESP_OK) {
            ESP_LOGW(TAG, "Wi-Fi start failed (%s)", esp_err_to_name(start_err));
        }
    } else if (wifi_err == ESP_ERR_NVS_NOT_FOUND) {
        ESP_LOGI(TAG, "Wi-Fi unconfigured; set it up in Vibe Mode");
    } else {
        ESP_LOGW(TAG, "Shared Wi-Fi configuration unavailable (%s); check Vibe Mode settings",
                 esp_err_to_name(wifi_err));
    }
    mbedtls_platform_zeroize(&wifi, sizeof(wifi));

    esp_gsp_config_t config;
    const esp_err_t err = ui_bundle_open(&config);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "GSP UI unavailable (0x%x); Recovery RPC remains active", err);
        return;
    }
    esp_gsp_esp_lcd_config_t display;
    const esp_err_t display_err = app_display_init(&display);
    if (display_err != ESP_OK) {
        ESP_LOGE(TAG, "Display unavailable (0x%x); Recovery RPC remains active", display_err);
        return;
    }
    ESP_ERROR_CHECK(iris_screen_mirror_init());
    ESP_ERROR_CHECK(esp_gsp_esp_lcd_start(&config, &display, &application.ui));
    ESP_ERROR_CHECK(iris_screen_mirror_attach(application.ui));

    /* Glue: backend client + camera + Agora + worker task, then the UI feeding it. */
    const app_session_config_t session_config = {
        .backend_base_url = CONFIG_PARC_BACKEND_URL,
        .station_id = CONFIG_PARC_STATION_ID,
    };
    ESP_ERROR_CHECK(app_session_create(&session_config, &application.session));
    const app_ui_callbacks_t ui_callbacks = app_session_ui_callbacks(application.session);
    /* The screen controller's first render can fail transiently while everything else is
     * starting (Wi-Fi, voice, camera). Retry briefly and never abort: a crash here loops the
     * board back into Vibe Mode, while staying up keeps Iris reachable for diagnosis. */
    esp_gsp_err_t ui_err = ESP_GSP_FAIL;
    for (int attempt = 1; attempt <= UI_CREATE_ATTEMPTS; ++attempt) {
        ui_err = app_ui_create(application.ui, &ui_callbacks, &application.controller);
        if (ui_err == ESP_GSP_OK) {
            break;
        }
        ESP_LOGE(TAG, "app_ui_create failed (0x%x), attempt %d/%d", (unsigned)ui_err, attempt,
                 UI_CREATE_ATTEMPTS);
        vTaskDelay(pdMS_TO_TICKS(UI_CREATE_RETRY_MS));
    }
    if (ui_err != ESP_GSP_OK) {
        ESP_LOGE(TAG, "screen controller unavailable (0x%x); Iris and the session stay up",
                 (unsigned)ui_err);
        return;
    }
    app_session_attach_ui(application.session, application.controller);
    /* GSP retains the callback context. Device UI/controller live until reboot;
     * teardown requires quiescing GSP before app_ui_destroy(), then closing UI. */
    ESP_LOGI(TAG, "ParcESP ready");
}
