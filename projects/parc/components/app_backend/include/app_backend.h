// SPDX-License-Identifier: Apache-2.0
#pragma once

/*
 * app_backend — BACKEND part (device-side client of backend/).
 * Wire format: docs/parc/interfaces.md#http-api-backend. Changing this header or the
 * HTTP API: update docs/parc/interfaces.md in the same commit and tell the team.
 */

#include "app_agora.h"
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define APP_BACKEND_URL_MAX        128  /**< Bytes incl. NUL. */
#define APP_BACKEND_SESSION_ID_MAX 64   /**< Bytes incl. NUL. */

typedef struct app_backend *app_backend_handle_t;

typedef struct {
    char base_url[APP_BACKEND_URL_MAX];   /**< e.g. "http://192.168.1.10:8000" */
    char device_id[APP_BACKEND_SESSION_ID_MAX];
} app_backend_config_t;

/** Result of POST /api/v1/sessions. */
typedef struct {
    char session_id[APP_BACKEND_SESSION_ID_MAX];
    app_agora_join_params_t join;         /**< Pass straight to app_agora_join(). */
} app_backend_session_t;

/** Create the client; config is copied. No network I/O. */
esp_err_t app_backend_create(const app_backend_config_t *config, app_backend_handle_t *out_handle);

/** BLOCKING (up to ~10 s): ask the backend to start an agent and return join params.
 * Call from a worker task, never from a UI or Agora callback. */
esp_err_t app_backend_start_session(app_backend_handle_t handle, app_backend_session_t *out_session);

/** BLOCKING: tell the backend to stop the agent for session_id. */
esp_err_t app_backend_stop_session(app_backend_handle_t handle, const char *session_id);

esp_err_t app_backend_destroy(app_backend_handle_t *handle);

#ifdef __cplusplus
}
#endif
