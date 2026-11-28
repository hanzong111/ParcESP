// SPDX-License-Identifier: Apache-2.0
#include "app_session.h"

#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "app_agora.h"
#include "app_backend.h"
#include "app_camera.h"
#include "app_session_map.h"
#include "app_ui_station.h"
#include "esp_log.h"
#include "sdkconfig.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

static const char *TAG = "app_session";

#ifdef CONFIG_PARC_VOICE
#define PARC_VOICE_ENABLED true
#else
#define PARC_VOICE_ENABLED false
#endif

#define SESSION_QUEUE_LEN       8
#define SESSION_TASK_STACK      8192
#define SESSION_TASK_PRIORITY   5
#define POLL_INTERVAL_MS        1000   /* Backend state poll while online. */
#define OFFLINE_POLL_MS         3000   /* Slower retries while the backend is unreachable. */
#define VOICE_RETRY_MS          10000

typedef enum {
    EVT_REQUEST,          /* packing screen: label / next / repeat / inspect / override / abort */
    EVT_TALK,             /* voice chip: connect / disconnect */
    EVT_AGORA_STATE,
    EVT_REMOTE_SPEAKING,
} session_event_kind_t;

typedef struct {
    session_event_kind_t kind;
    union {
        app_ui_request_t request;
        bool talk_on;
        struct {
            app_agora_state_t state;
            esp_err_t reason;
        } agora;
        bool speaking;
    };
} session_event_t;

/* Single owner: every field except `ui` and `queue` is touched only by the worker task.
 * `ui` is published once by app_session_attach_ui(); callbacks only use `queue`. */
struct app_session {
    QueueHandle_t queue;
    _Atomic(app_ui_handle_t) ui;
    app_backend_handle_t backend;
    app_camera_handle_t camera;      /* NULL if no camera: photo requests fail with a toast. */
    app_agora_handle_t agora;        /* NULL if voice is unavailable. */

    app_backend_state_t state;       /* Last good backend state (~2 KB, heap-owned). */
    app_ui_station_t screen;         /* Scratch for the mapped screen state (~1.5 KB). */
    bool have_state;
    bool offline;
    uint32_t shown_version;
    bool shown_any;                  /* version 0 is a real state: compare only after a push */

    bool voice_wanted;               /* Voice chip on (default) */
    bool voice_joined;               /* join requested and not failed/left */
    app_agora_join_params_t join;    /* ~650 B, heap-owned. */
    int64_t next_poll_us;
    int64_t next_voice_us;
    uint32_t capture_served;         /* Last voice photo request taken (state.capture_seq). */
};

static int64_t now_us(void)
{
    return esp_timer_get_time();
}

static void post(struct app_session *s, const session_event_t *event)
{
    if (xQueueSend(s->queue, event, 0) != pdTRUE) {
        ESP_LOGW(TAG, "event queue full; dropped kind=%d", (int)event->kind);
    }
}

/* ---------------- callbacks from other parts: enqueue only ---------------- */

static void on_ui_request(app_ui_request_t request, void *ctx)
{
    const session_event_t event = {.kind = EVT_REQUEST, .request = request};
    post(ctx, &event);
}

static void on_ui_action(app_ui_action_t action, void *ctx)
{
    const session_event_t event = {.kind = EVT_TALK, .talk_on = action == APP_UI_ACTION_TALK_START};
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

/* ---------------- screen ---------------- */

static void show_state(struct app_session *s)
{
    app_ui_handle_t ui = atomic_load(&s->ui);
    if (!ui || !s->have_state || (s->shown_any && s->state.version == s->shown_version)) {
        return;
    }
    app_session_map_state(&s->state, &s->screen);
    if (app_ui_station_set_state(ui, &s->screen) == ESP_GSP_OK) {
        s->shown_version = s->state.version;
        s->shown_any = true;
    }
}

static void request_failed(struct app_session *s, app_ui_request_t request, const char *message)
{
    app_ui_handle_t ui = atomic_load(&s->ui);
    if (ui) {
        app_ui_station_request_failed(ui, request, message);
    }
}

static void set_voice_status(struct app_session *s, app_ui_status_t status, const char *message)
{
    app_ui_handle_t ui = atomic_load(&s->ui);
    if (ui) {
        app_ui_set_status(ui, status);
        app_ui_set_message(ui, message);
    }
}

/* ---------------- backend ---------------- */

static const char *error_message(esp_err_t err)
{
    switch (err) {
    case ESP_ERR_INVALID_STATE:
        return "Not possible right now";              /* 409 wrong_stage / busy */
    case ESP_ERR_INVALID_SIZE:
    case ESP_ERR_INVALID_ARG:
        return "Photo rejected, try again";
    case ESP_ERR_INVALID_RESPONSE:
        return "Bad reply from the packing server";
    default:
        return "Network error: packing server unreachable";
    }
}

/* After any request: success pushes the new state; failure becomes a toast. */
static void after_request(struct app_session *s, app_ui_request_t request, esp_err_t err)
{
    if (err == ESP_OK) {
        s->have_state = true;
        s->offline = false;
        show_state(s);
        return;
    }
    ESP_LOGW(TAG, "request %d failed: %s", (int)request, esp_err_to_name(err));
    if (err != ESP_ERR_INVALID_STATE && err != ESP_ERR_INVALID_SIZE &&
            err != ESP_ERR_INVALID_ARG && err != ESP_ERR_INVALID_RESPONSE) {
        s->offline = true;
    }
    request_failed(s, request, error_message(err));
    s->next_poll_us = 0;   /* re-sync at once */
}

static void poll_state(struct app_session *s)
{
    esp_err_t err = app_backend_get_state(s->backend, &s->state);
    if (err == ESP_OK) {
        s->have_state = true;
        s->offline = false;
        show_state(s);
    } else if (!s->offline) {
        ESP_LOGW(TAG, "poll failed: %s", esp_err_to_name(err));
        s->offline = true;
    }
    s->next_poll_us = now_us() + 1000LL * (s->offline ? OFFLINE_POLL_MS : POLL_INTERVAL_MS);
}

static void send_photo(struct app_session *s, app_ui_request_t request)
{
    const bool inspection = request == APP_UI_REQ_INSPECT;
    if (!s->camera) {
        request_failed(s, request, "No camera attached");
        return;
    }
    app_camera_photo_t photo = {0};
    esp_err_t err = app_camera_capture(s->camera, inspection ? APP_CAMERA_SHOT_PARCEL
                                                             : APP_CAMERA_SHOT_LABEL, &photo);
    if (err != ESP_OK) {
        request_failed(s, request, "Camera failed, try again");
        return;
    }
    const app_backend_photo_t upload = {.data = photo.data, .len = photo.len};
    err = inspection ? app_backend_post_inspection(s->backend, &upload, 1, &s->state)
                     : app_backend_post_label(s->backend, &upload, &s->state);
    app_camera_release(s->camera, &photo);
    after_request(s, request, err);
}

/* The voice agent asked for a photo ("next" / "take the photo"): take it exactly like the
 * matching screen tap. Each request (capture_seq) is served once. */
static void serve_voice_capture(struct app_session *s)
{
    if (!s->have_state || s->state.capture == APP_BACKEND_CAPTURE_NONE ||
            s->state.capture_seq == s->capture_served) {
        return;
    }
    s->capture_served = s->state.capture_seq;
    ESP_LOGI(TAG, "voice photo request %u", (unsigned)s->capture_served);
    send_photo(s, s->state.capture == APP_BACKEND_CAPTURE_PARCEL ? APP_UI_REQ_INSPECT
                                                                  : APP_UI_REQ_CAPTURE_LABEL);
}

static void handle_request(struct app_session *s, app_ui_request_t request)
{
    app_backend_action_t action;
    switch (request) {
    case APP_UI_REQ_CAPTURE_LABEL:
    case APP_UI_REQ_INSPECT:
        send_photo(s, request);
        return;
    case APP_UI_REQ_OVERRIDE: {
        char pin[9] = {0};
        app_ui_handle_t ui = atomic_load(&s->ui);
        esp_err_t err = ui && app_ui_station_read_pin(ui, pin) == ESP_GSP_OK
                        ? app_backend_post_override(s->backend, pin, &s->state)
                        : ESP_ERR_INVALID_ARG;
        memset(pin, 0, sizeof(pin));
        after_request(s, request, err);
        return;
    }
    case APP_UI_REQ_NEXT:
        action = APP_BACKEND_ACTION_NEXT;
        break;
    case APP_UI_REQ_REPEAT:
        action = APP_BACKEND_ACTION_REPEAT;
        break;
    case APP_UI_REQ_ABORT:
        action = APP_BACKEND_ACTION_ABORT;
        break;
    default:
        return;
    }
    after_request(s, request, app_backend_post_action(s->backend, action, &s->state));
}

/* ---------------- voice (one long-lived channel per station) ---------------- */

static void try_join_voice(struct app_session *s)
{
    s->next_voice_us = now_us() + 1000LL * VOICE_RETRY_MS;
    if (!s->agora || !s->voice_wanted || s->voice_joined || s->offline || !s->have_state) {
        return;
    }
    set_voice_status(s, APP_UI_STATUS_CONNECTING, NULL);
    esp_err_t err = app_backend_get_voice(s->backend, &s->join);
    if (err == ESP_OK) {
        err = app_agora_join(s->agora, &s->join);
    }
    memset(s->join.token, 0, sizeof(s->join.token));
    if (err == ESP_OK) {
        s->voice_joined = true;
    } else {
        ESP_LOGW(TAG, "voice join failed: %s (retry in %d s)", esp_err_to_name(err),
                 VOICE_RETRY_MS / 1000);
        set_voice_status(s, APP_UI_STATUS_ERROR, "Voice unavailable, retrying");
    }
}

static void handle_talk(struct app_session *s, bool on)
{
    s->voice_wanted = on && PARC_VOICE_ENABLED;
    if (!PARC_VOICE_ENABLED) {
        set_voice_status(s, APP_UI_STATUS_IDLE, "Voice is turned off in this build");
        return;
    }
    if (!s->agora) {
        set_voice_status(s, APP_UI_STATUS_ERROR, "Voice not available on this device");
        return;
    }
    if (on) {
        s->next_voice_us = 0;           /* join on the next loop */
    } else {
        app_agora_leave(s->agora);
        s->voice_joined = false;
        set_voice_status(s, APP_UI_STATUS_IDLE, NULL);
    }
}

static void handle_agora(struct app_session *s, app_agora_state_t state, esp_err_t reason)
{
    switch (state) {
    case APP_AGORA_STATE_JOINED:
        set_voice_status(s, APP_UI_STATUS_LISTENING, NULL);
        break;
    case APP_AGORA_STATE_JOINING:
        set_voice_status(s, APP_UI_STATUS_CONNECTING, NULL);
        break;
    case APP_AGORA_STATE_FAILED:
        ESP_LOGW(TAG, "voice lost: %s", esp_err_to_name(reason));
        app_agora_leave(s->agora);
        s->voice_joined = false;
        s->next_voice_us = now_us() + 1000LL * VOICE_RETRY_MS;
        set_voice_status(s, APP_UI_STATUS_ERROR, "Voice lost, reconnecting");
        break;
    case APP_AGORA_STATE_IDLE:
        if (!s->voice_wanted) {
            set_voice_status(s, APP_UI_STATUS_IDLE, NULL);
        }
        break;
    }
}

/* ---------------- worker task ---------------- */

static void session_task(void *arg)
{
    struct app_session *s = arg;
    session_event_t event;
    for (;;) {
        const int64_t now = now_us();
        int64_t wait_us = s->next_poll_us - now;
        if (s->voice_wanted && !s->voice_joined && s->next_voice_us - now < wait_us) {
            wait_us = s->next_voice_us - now;
        }
        const TickType_t wait = wait_us > 0 ? pdMS_TO_TICKS(wait_us / 1000) : 0;
        if (xQueueReceive(s->queue, &event, wait) == pdTRUE) {
            switch (event.kind) {
            case EVT_REQUEST:
                handle_request(s, event.request);
                break;
            case EVT_TALK:
                handle_talk(s, event.talk_on);
                break;
            case EVT_AGORA_STATE:
                handle_agora(s, event.agora.state, event.agora.reason);
                break;
            case EVT_REMOTE_SPEAKING:
                if (s->voice_joined) {
                    set_voice_status(s, event.speaking ? APP_UI_STATUS_SPEAKING
                                                       : APP_UI_STATUS_LISTENING, NULL);
                }
                break;
            }
        }
        if (now_us() >= s->next_poll_us) {
            poll_state(s);
        }
        serve_voice_capture(s);
        if (s->voice_wanted && !s->voice_joined && now_us() >= s->next_voice_us) {
            try_join_voice(s);
        }
    }
}

/* ---------------- public API ---------------- */

esp_err_t app_session_create(const app_session_config_t *config, app_session_handle_t *out_handle)
{
    if (!config || !config->backend_base_url || !config->station_id || !out_handle) {
        return ESP_ERR_INVALID_ARG;
    }
    *out_handle = NULL;
    struct app_session *s = calloc(1, sizeof(*s));
    if (!s) {
        return ESP_ERR_NO_MEM;
    }
    atomic_init(&s->ui, NULL);
    s->voice_wanted = PARC_VOICE_ENABLED;   /* off: no voice attempts */
    esp_err_t err = ESP_ERR_NO_MEM;
    s->queue = xQueueCreate(SESSION_QUEUE_LEN, sizeof(session_event_t));
    if (!s->queue) {
        goto fail;
    }

    app_backend_config_t backend_config = {0};
    snprintf(backend_config.base_url, sizeof(backend_config.base_url), "%s", config->backend_base_url);
    snprintf(backend_config.station_id, sizeof(backend_config.station_id), "%s", config->station_id);
    err = app_backend_create(&backend_config, &s->backend);
    if (err != ESP_OK) {
        goto fail;
    }

    /* Camera and voice are optional: the flow still runs by screen without them. */
    if (app_camera_create(&s->camera) != ESP_OK) {
        ESP_LOGW(TAG, "camera unavailable; photo requests disabled");
        s->camera = NULL;
    }
    const app_agora_callbacks_t agora_callbacks = {
        .on_state = on_agora_state,
        .on_remote_speaking = on_remote_speaking,
        .ctx = s,
    };
    if (!PARC_VOICE_ENABLED) {
        s->agora = NULL;
        ESP_LOGI(TAG, "voice disabled (CONFIG_PARC_VOICE)");
    } else if (app_agora_create(&agora_callbacks, &s->agora) != ESP_OK) {
        ESP_LOGW(TAG, "voice unavailable");
        s->agora = NULL;
    }

    if (xTaskCreate(session_task, "app_session", SESSION_TASK_STACK, s,
                    SESSION_TASK_PRIORITY, NULL) != pdPASS) {
        err = ESP_ERR_NO_MEM;
        goto fail;
    }
    *out_handle = s;
    return ESP_OK;

fail:
    app_agora_destroy(&s->agora);
    app_camera_destroy(&s->camera);
    app_backend_destroy(&s->backend);
    if (s->queue) {
        vQueueDelete(s->queue);
    }
    free(s);
    return err;
}

app_ui_callbacks_t app_session_ui_callbacks(app_session_handle_t handle)
{
    return (app_ui_callbacks_t) {.on_action = on_ui_action, .ctx = handle};
}

void app_session_attach_ui(app_session_handle_t handle, app_ui_handle_t ui)
{
    if (!handle || !ui) {
        return;
    }
    app_ui_station_set_handler(ui, on_ui_request, handle);
    atomic_store(&handle->ui, ui);
}
