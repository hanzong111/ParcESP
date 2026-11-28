// SPDX-License-Identifier: Apache-2.0
#pragma once

/*
 * app_session — device glue, owned by the BACKEND part. The only component that knows
 * the UI, the backend client, the camera and Agora:
 *   screen request -> camera photo / backend call -> backend state -> app_ui_station_set_state()
 *   backend voice params -> app_agora_join()   (one long-lived channel per station)
 * All work happens on one worker task fed by a queue; see ../README.md.
 */

#include "app_ui.h"
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    const char *backend_base_url;  /**< e.g. "http://192.168.1.10:8000". Copied. */
    const char *station_id;        /**< e.g. "st1", [A-Za-z0-9_-]{1,32}. Copied. */
} app_session_config_t;

typedef struct app_session *app_session_handle_t;

/** Create backend client, camera, Agora and the worker task. Call before app_ui_create().
 * The UI is attached later with app_session_attach_ui(). Lives until reboot. */
esp_err_t app_session_create(const app_session_config_t *config, app_session_handle_t *out_handle);

/** Callbacks to pass to app_ui_create(); they only enqueue work for the worker task. */
app_ui_callbacks_t app_session_ui_callbacks(app_session_handle_t handle);

/** Give the session the UI to update. Call once, right after app_ui_create(). */
void app_session_attach_ui(app_session_handle_t handle, app_ui_handle_t ui);

#ifdef __cplusplus
}
#endif
