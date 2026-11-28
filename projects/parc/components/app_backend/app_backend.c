// SPDX-License-Identifier: Apache-2.0
/*
 * STUB implementation: returns the same fake session as the backend's mock mode,
 * without any network I/O, so integration can be tested before Wi-Fi/HTTP exist.
 * TODO(backend): implement with esp_http_client + a JSON parser against
 * docs/parc/interfaces.md#http-api-backend; keep include/app_backend.h unchanged.
 */
#include "app_backend.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_log.h"

static const char *TAG = "app_backend";

struct app_backend {
    app_backend_config_t config;
    unsigned next_session;
};

esp_err_t app_backend_create(const app_backend_config_t *config, app_backend_handle_t *out_handle)
{
    if (!config || !out_handle) {
        return ESP_ERR_INVALID_ARG;
    }
    *out_handle = NULL;
    struct app_backend *backend = calloc(1, sizeof(*backend));
    if (!backend) {
        return ESP_ERR_NO_MEM;
    }
    backend->config = *config;
    ESP_LOGW(TAG, "STUB backend client in use (no HTTP); base_url=%s", config->base_url);
    *out_handle = backend;
    return ESP_OK;
}

esp_err_t app_backend_start_session(app_backend_handle_t handle, app_backend_session_t *out_session)
{
    if (!handle || !out_session) {
        return ESP_ERR_INVALID_ARG;
    }
    memset(out_session, 0, sizeof(*out_session));
    snprintf(out_session->session_id, sizeof(out_session->session_id), "mock-%u",
             ++handle->next_session);
    snprintf(out_session->join.app_id, sizeof(out_session->join.app_id), "mock-app-id");
    snprintf(out_session->join.channel, sizeof(out_session->join.channel), "mock-channel-%u",
             handle->next_session);
    snprintf(out_session->join.token, sizeof(out_session->join.token), "mock-token");
    out_session->join.uid = 1001;
    ESP_LOGW(TAG, "STUB start_session -> %s", out_session->session_id);
    return ESP_OK;
}

esp_err_t app_backend_stop_session(app_backend_handle_t handle, const char *session_id)
{
    if (!handle || !session_id) {
        return ESP_ERR_INVALID_ARG;
    }
    ESP_LOGW(TAG, "STUB stop_session %s", session_id);
    return ESP_OK;
}

esp_err_t app_backend_destroy(app_backend_handle_t *handle)
{
    if (!handle) {
        return ESP_ERR_INVALID_ARG;
    }
    free(*handle);
    *handle = NULL;
    return ESP_OK;
}
