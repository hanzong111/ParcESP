// SPDX-License-Identifier: Apache-2.0
#include "app_wifi.h"

#include <string.h>

#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"

static const char *TAG = "app_wifi";

#define CONNECTED_BIT BIT0
#define RETRY_DELAY_MS 2000

/* Single owner: written only during app_wifi_start() and by the default event loop task. */
static struct {
    EventGroupHandle_t events;
    bool started;
} wifi;

static void on_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    (void)data;
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        esp_wifi_connect();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        xEventGroupClearBits(wifi.events, CONNECTED_BIT);
        ESP_LOGW(TAG, "disconnected; retrying");
        /* Runs on the event loop task: a short delay avoids a tight reconnect loop. */
        vTaskDelay(pdMS_TO_TICKS(RETRY_DELAY_MS));
        esp_wifi_connect();
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        const ip_event_got_ip_t *got = data;
        ESP_LOGI(TAG, "connected, ip " IPSTR, IP2STR(&got->ip_info.ip));
        xEventGroupSetBits(wifi.events, CONNECTED_BIT);
    }
}

static esp_err_t tolerate_started(esp_err_t err)
{
    /* netif / default loop may already exist (e.g. started by Iris). */
    return err == ESP_ERR_INVALID_STATE ? ESP_OK : err;
}

esp_err_t app_wifi_start(const app_config_wifi_t *credentials)
{
    if (!credentials || credentials->ssid[0] == '\0') {
        return ESP_ERR_INVALID_ARG;
    }
    if (wifi.started) {
        return ESP_ERR_INVALID_STATE;
    }
    wifi.events = xEventGroupCreate();
    if (!wifi.events) {
        return ESP_ERR_NO_MEM;
    }
    esp_err_t err = tolerate_started(esp_netif_init());
    if (err == ESP_OK) {
        err = tolerate_started(esp_event_loop_create_default());
    }
    if (err == ESP_OK && !esp_netif_create_default_wifi_sta()) {
        err = ESP_FAIL;
    }
    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    if (err == ESP_OK) {
        err = esp_wifi_init(&init);
    }
    if (err == ESP_OK) {
        err = esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_event, NULL);
    }
    if (err == ESP_OK) {
        err = esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_event, NULL);
    }
    wifi_config_t config = {0};
    memcpy(config.sta.ssid, credentials->ssid, strnlen(credentials->ssid, sizeof(config.sta.ssid)));
    memcpy(config.sta.password, credentials->password,
           strnlen(credentials->password, sizeof(config.sta.password)));
    /* Credentials come from Vibe Mode's shared store: keep them in RAM only. */
    if (err == ESP_OK) {
        err = esp_wifi_set_storage(WIFI_STORAGE_RAM);
    }
    if (err == ESP_OK) {
        err = esp_wifi_set_mode(WIFI_MODE_STA);
    }
    if (err == ESP_OK) {
        err = esp_wifi_set_config(WIFI_IF_STA, &config);
    }
    memset(&config, 0, sizeof(config));
    if (err == ESP_OK) {
        err = esp_wifi_start();
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "start failed: %s", esp_err_to_name(err));
        return err;
    }
    wifi.started = true;
    return ESP_OK;
}

bool app_wifi_is_connected(void)
{
    return wifi.events && (xEventGroupGetBits(wifi.events) & CONNECTED_BIT);
}

esp_err_t app_wifi_wait_connected(uint32_t timeout_ms)
{
    if (!wifi.events) {
        return ESP_ERR_INVALID_STATE;
    }
    EventBits_t bits = xEventGroupWaitBits(wifi.events, CONNECTED_BIT, pdFALSE, pdTRUE,
                                           pdMS_TO_TICKS(timeout_ms));
    return (bits & CONNECTED_BIT) ? ESP_OK : ESP_ERR_TIMEOUT;
}
