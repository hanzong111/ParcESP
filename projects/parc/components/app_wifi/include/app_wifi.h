// SPDX-License-Identifier: Apache-2.0
#pragma once

/*
 * app_wifi — BACKEND part. Connects the device to Wi-Fi as a station using the
 * credentials saved in Vibe Mode, and keeps reconnecting in the background.
 * Singleton: ESP-IDF's Wi-Fi driver is global, so there is no handle.
 */

#include <stdbool.h>
#include <stdint.h>

#include "app_config.h"
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Start connecting; returns without waiting. Credentials are copied (caller clears its copy).
 * Call once from task context. ESP_ERR_INVALID_STATE if already started. */
esp_err_t app_wifi_start(const app_config_wifi_t *credentials);

/** True while the device has an IP address. Any task. */
bool app_wifi_is_connected(void);

/** Block until connected or timeout_ms passes. ESP_OK or ESP_ERR_TIMEOUT. Any task. */
esp_err_t app_wifi_wait_connected(uint32_t timeout_ms);

#ifdef __cplusplus
}
#endif
