// SPDX-License-Identifier: Apache-2.0
/*
 * STUB implementation so the whole firmware builds and integration can be tested
 * before the Agora SDK is integrated. It never touches audio or the network:
 * join() reports JOINED immediately, leave() reports IDLE.
 * TODO(agora): replace with the real SDK; keep include/app_agora.h unchanged.
 */
#include "app_agora.h"

#include <stdlib.h>
#include <string.h>

#include "esp_log.h"

static const char *TAG = "app_agora";

struct app_agora {
    app_agora_callbacks_t callbacks;
    app_agora_state_t state;
    bool mic_muted;
};

static void report(struct app_agora *agora, app_agora_state_t state, esp_err_t reason)
{
    agora->state = state;
    if (agora->callbacks.on_state) {
        agora->callbacks.on_state(state, reason, agora->callbacks.ctx);
    }
}

esp_err_t app_agora_create(const app_agora_callbacks_t *callbacks, app_agora_handle_t *out_handle)
{
    if (!callbacks || !out_handle) {
        return ESP_ERR_INVALID_ARG;
    }
    *out_handle = NULL;
    struct app_agora *agora = calloc(1, sizeof(*agora));
    if (!agora) {
        return ESP_ERR_NO_MEM;
    }
    agora->callbacks = *callbacks;
    agora->state = APP_AGORA_STATE_IDLE;
    ESP_LOGW(TAG, "STUB Agora in use: no audio is streamed");
    *out_handle = agora;
    return ESP_OK;
}

esp_err_t app_agora_join(app_agora_handle_t handle, const app_agora_join_params_t *params)
{
    if (!handle || !params || params->channel[0] == '\0') {
        return ESP_ERR_INVALID_ARG;
    }
    if (handle->state != APP_AGORA_STATE_IDLE && handle->state != APP_AGORA_STATE_FAILED) {
        return ESP_ERR_INVALID_STATE;
    }
    ESP_LOGW(TAG, "STUB join channel=%s uid=%u", params->channel, (unsigned)params->uid);
    report(handle, APP_AGORA_STATE_JOINING, ESP_OK);
    report(handle, APP_AGORA_STATE_JOINED, ESP_OK);
    return ESP_OK;
}

esp_err_t app_agora_leave(app_agora_handle_t handle)
{
    if (!handle) {
        return ESP_ERR_INVALID_ARG;
    }
    if (handle->state != APP_AGORA_STATE_IDLE) {
        ESP_LOGW(TAG, "STUB leave");
        report(handle, APP_AGORA_STATE_IDLE, ESP_OK);
    }
    return ESP_OK;
}

esp_err_t app_agora_set_mic_muted(app_agora_handle_t handle, bool muted)
{
    if (!handle) {
        return ESP_ERR_INVALID_ARG;
    }
    handle->mic_muted = muted;
    return ESP_OK;
}

esp_err_t app_agora_destroy(app_agora_handle_t *handle)
{
    if (!handle) {
        return ESP_ERR_INVALID_ARG;
    }
    if (*handle) {
        app_agora_leave(*handle);
        free(*handle);
        *handle = NULL;
    }
    return ESP_OK;
}
