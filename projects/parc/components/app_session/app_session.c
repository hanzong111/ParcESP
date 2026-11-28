// SPDX-License-Identifier: Apache-2.0
#include "app_session.h"

#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "app_agora.h"
#include "app_backend.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

static const char *TAG = "app_session";

#define SESSION_QUEUE_LEN      8
#define SESSION_TASK_STACK     6144
#define SESSION_TASK_PRIORITY  5

typedef enum {
    EVT_UI_ACTION,
    EVT_AGORA_STATE,
    EVT_REMOTE_SPEAKING,
} session_event_kind_t;

typedef struct {
    session_event_kind_t kind;
    union {
        app_ui_action_t action;
        struct {
            app_agora_state_t state;
            esp_err_t reason;
        } agora;
        bool speaking;
    };
} session_event_t;

/* Single owner: every field below except `ui` is touched only by the worker task.
 * `ui` is published once by app_session_attach_ui() before any UI action can arrive. */
struct app_session {
    QueueHandle_t queue;
    app_backend_handle_t backend;
    app_agora_handle_t agora;
    _Atomic(app_ui_handle_t) ui;
    bool active;
    app_backend_session_t current;
};

static void post(struct app_session *session, const session_event_t *event)
{
    if (xQueueSend(session->queue, event, 0) != pdTRUE) {
        ESP_LOGW(TAG, "event queue full; dropped kind=%d", (int)event->kind);
    }
}

/* ---- callbacks from other parts: only enqueue, never block ---- */

static void on_ui_action(app_ui_action_t action, void *ctx)
{
    const session_event_t event = {.kind = EVT_UI_ACTION, .action = action};
    post(ctx, &event);
}

static void on_agora_state(app_agora_state_t state, esp_err_t reason, void *ctx)
{
    const session_event_t event = {.kind = EVT_AGORA_STATE, .agora = {state, reason}};
    post(ctx, &event);
}

static void on_remote_speaking(bool speaking, void *ctx)
{
    const session_event_t event = {.kind = EVT_REMOTE_SPEAKING, .speaking = speaking};
    post(ctx, &event);
}

/* ---- worker task ---- */

static void show(struct app_session *session, app_ui_status_t status, const char *message)
{
    app_ui_handle_t ui = atomic_load(&session->ui);
    if (ui) {
        app_ui_set_status(ui, status);
        app_ui_set_message(ui, message);
    }
}

static void end_session(struct app_session *session)
{
    if (!session->active) {
        return;
    }
    app_agora_leave(session->agora);
    const esp_err_t err = app_backend_stop_session(session->backend, session->current.session_id);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "stop_session failed: %s", esp_err_to_name(err));
    }
    session->active = false;
}

static void start_session(struct app_session *session)
{
    if (session->active) {
        return;
    }
    show(session, APP_UI_STATUS_CONNECTING, "Connecting...");
    esp_err_t err = app_backend_start_session(session->backend, &session->current);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "start_session failed: %s", esp_err_to_name(err));
        show(session, APP_UI_STATUS_ERROR, "Server unavailable");
        return;
    }
    session->active = true;
    err = app_agora_join(session->agora, &session->current.join);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "agora join failed: %s", esp_err_to_name(err));
        end_session(session);
        show(session, APP_UI_STATUS_ERROR, "Voice link failed");
    }
}

static void handle(struct app_session *session, const session_event_t *event)
{
    switch (event->kind) {
    case EVT_UI_ACTION:
        if (event->action == APP_UI_ACTION_TALK_START) {
            start_session(session);
        } else {
            end_session(session);
            show(session, APP_UI_STATUS_IDLE, NULL);
        }
        break;
    case EVT_AGORA_STATE:
        if (event->agora.state == APP_AGORA_STATE_JOINED) {
            show(session, APP_UI_STATUS_LISTENING, NULL);
        } else if (event->agora.state == APP_AGORA_STATE_FAILED) {
            ESP_LOGE(TAG, "agora failed: %s", esp_err_to_name(event->agora.reason));
            end_session(session);
            show(session, APP_UI_STATUS_ERROR, "Voice link lost");
        }
        break;
    case EVT_REMOTE_SPEAKING:
        if (session->active) {
            show(session, event->speaking ? APP_UI_STATUS_SPEAKING : APP_UI_STATUS_LISTENING, NULL);
        }
        break;
    }
}

static void session_task(void *arg)
{
    struct app_session *session = arg;
    session_event_t event;
    for (;;) {
        if (xQueueReceive(session->queue, &event, portMAX_DELAY) == pdTRUE) {
            handle(session, &event);
        }
    }
}

/* ---- public API ---- */

esp_err_t app_session_create(const app_session_config_t *config, app_session_handle_t *out_handle)
{
    if (!config || !config->backend_base_url || !config->device_id || !out_handle) {
        return ESP_ERR_INVALID_ARG;
    }
    *out_handle = NULL;
    struct app_session *session = calloc(1, sizeof(*session));
    if (!session) {
        return ESP_ERR_NO_MEM;
    }
    atomic_init(&session->ui, NULL);
    esp_err_t err = ESP_ERR_NO_MEM;
    session->queue = xQueueCreate(SESSION_QUEUE_LEN, sizeof(session_event_t));
    if (!session->queue) {
        goto fail;
    }

    app_backend_config_t backend_config = {0};
    snprintf(backend_config.base_url, sizeof(backend_config.base_url), "%s", config->backend_base_url);
    snprintf(backend_config.device_id, sizeof(backend_config.device_id), "%s", config->device_id);
    err = app_backend_create(&backend_config, &session->backend);
    if (err != ESP_OK) {
        goto fail;
    }

    const app_agora_callbacks_t agora_callbacks = {
        .on_state = on_agora_state,
        .on_remote_speaking = on_remote_speaking,
        .ctx = session,
    };
    err = app_agora_create(&agora_callbacks, &session->agora);
    if (err != ESP_OK) {
        goto fail;
    }

    if (xTaskCreate(session_task, "app_session", SESSION_TASK_STACK, session,
                    SESSION_TASK_PRIORITY, NULL) != pdPASS) {
        err = ESP_ERR_NO_MEM;
        goto fail;
    }
    *out_handle = session;
    return ESP_OK;

fail:
    app_agora_destroy(&session->agora);
    app_backend_destroy(&session->backend);
    if (session->queue) {
        vQueueDelete(session->queue);
    }
    free(session);
    return err;
}

app_ui_callbacks_t app_session_ui_callbacks(app_session_handle_t handle)
{
    return (app_ui_callbacks_t) {.on_action = on_ui_action, .ctx = handle};
}

void app_session_attach_ui(app_session_handle_t handle, app_ui_handle_t ui)
{
    if (handle) {
        atomic_store(&handle->ui, ui);
    }
}
