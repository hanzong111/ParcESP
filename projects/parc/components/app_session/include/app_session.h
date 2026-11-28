// SPDX-License-Identifier: Apache-2.0
#pragma once

/*
 * app_session — glue, owned by the BACKEND part. The only component that knows about all three parts:
 * UI action -> backend session -> Agora join -> UI status.
 */

#include "app_ui.h"
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    const char *backend_base_url;  /**< Copied. */
    const char *device_id;         /**< Copied. */
} app_session_config_t;

typedef struct app_session *app_session_handle_t;

/** Create backend client, Agora and the worker task. Call before app_ui_create().
 * The UI is attached later with app_session_attach_ui(). */
esp_err_t app_session_create(const app_session_config_t *config, app_session_handle_t *out_handle);

/** Callbacks to pass to app_ui_create(); they forward UI actions to the worker task. */
app_ui_callbacks_t app_session_ui_callbacks(app_session_handle_t handle);

/** Give the session the UI to update. Call once, right after app_ui_create(). */
void app_session_attach_ui(app_session_handle_t handle, app_ui_handle_t ui);

#ifdef __cplusplus
}
#endif
