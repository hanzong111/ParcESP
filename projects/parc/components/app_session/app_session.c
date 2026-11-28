// SPDX-License-Identifier: Apache-2.0
#include "app_session.h"

#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "app_agora.h"
#include "app_backend.h"
#include "app_camera.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

static const char *TAG = "app_session";

#define SESSION_QUEUE_LEN       8
#define SESSION_TASK_STACK      8192
#define SESSION_TASK_PRIORITY   5
#define POLL_INTERVAL_MS        1000   /* Backend state poll while online. */
#define OFFLINE_POLL_MS         3000   /* Slower retries while the backend is unreachable. */
#define VOICE_RETRY_MS          10000
#define PIN_MAX                 12
#define LOCAL_ALERT_MAX         96
#define PROBLEM_MAX             192

typedef enum {
    EVT_UI_ACTION,
    EVT_OVERRIDE,
    EVT_AGORA_STATE,
    EVT_REMOTE_SPEAKING,
} session_event_kind_t;

typedef struct {
    session_event_kind_t kind;
    union {
        app_ui_action_t action;
        char pin[PIN_MAX + 1];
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
    app_camera_handle_t camera;      /* NULL if no camera: photo actions show an alert. */
    app_agora_handle_t agora;

    app_backend_state_t state;       /* Last good backend state (~2 KB, heap-owned). */
    bool have_state;
    bool offline;
    bool busy;                       /* Local: photo upload / inspection in flight. */
    char local_alert[LOCAL_ALERT_MAX];   /* Device-side problem shown instead of backend alert. */
    char problem[PROBLEM_MAX];       /* Scratch for the inspection problem line. */

    app_ui_voice_t voice;
    app_agora_join_params_t join;    /* ~650 B, heap-owned. */
    int64_t next_poll_us;
    int64_t next_voice_us;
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

static void on_ui_action(app_ui_action_t action, void *ctx)
{
    const session_event_t event = {.kind = EVT_UI_ACTION, .action = action};
    post(ctx, &event);
}

static void on_override(const char *pin, void *ctx)
{
    session_event_t event = {.kind = EVT_OVERRIDE};
    snprintf(event.pin, sizeof(event.pin), "%s", pin ? pin : "");
    post(ctx, &event);
    memset(&event, 0, sizeof(event));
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

/* ---------------- state -> screen ---------------- */

static app_ui_stage_t ui_stage(const struct app_session *s)
{
    if (s->offline || !s->have_state) {
        return APP_UI_STAGE_OFFLINE;
    }
    switch (s->state.stage) {
    case APP_BACKEND_STAGE_PACKING:
        return APP_UI_STAGE_PACKING;
    case APP_BACKEND_STAGE_INSPECTION:
        return APP_UI_STAGE_INSPECTION;
    case APP_BACKEND_STAGE_FINAL_SCAN:
        return APP_UI_STAGE_FINAL_SCAN;
    default:
        return APP_UI_STAGE_SCAN_LABEL;
    }
}

/* "missing 1 Ceramic mug; 2 extra Gel pen; unexpected red cup" */
static void build_problem(struct app_session *s)
{
    size_t used = 0;
    s->problem[0] = '\0';
    for (uint8_t i = 0; i < s->state.line_count && used < sizeof(s->problem); ++i) {
        const app_backend_line_t *l = &s->state.lines[i];
        int n = 0;
        if (l->seen < l->qty) {
            n = snprintf(s->problem + used, sizeof(s->problem) - used, "%smissing %u %.48s",
                         used ? "; " : "", (unsigned)(l->qty - l->seen), l->name);
        } else if (l->seen > l->qty) {
            n = snprintf(s->problem + used, sizeof(s->problem) - used, "%s%u extra %.48s",
                         used ? "; " : "", (unsigned)(l->seen - l->qty), l->name);
        }
        used += n > 0 ? (size_t)n : 0;
    }
    if (s->state.inspection_unexpected[0] && used < sizeof(s->problem)) {
        snprintf(s->problem + used, sizeof(s->problem) - used, "%sunexpected %.100s",
                 used ? "; " : "", s->state.inspection_unexpected);
    }
}

static void render(struct app_session *s)
{
    app_ui_handle_t ui = atomic_load(&s->ui);
    if (!ui) {
        return;
    }
    const app_backend_state_t *st = &s->state;
    app_ui_view_t view = {
        .stage = ui_stage(s),
        .busy = s->busy || (s->have_state && st->busy),
        .order_id = st->order_id,
        .packer = st->packer,
        .item_sku = "", .item_name = "", .item_variant = "",
        .item_index = st->packing_index,
        .item_total = st->packing_total,
        .packing_done = st->packing_done,
        .has_inspection = st->has_inspection,
        .inspection_passed = st->inspection_passed,
        .inspection_problem = "",
        .alert_code = st->has_alert ? st->alert_code : "",
        .alert_message = st->has_alert ? st->alert_message : "",
        .last_order_id = st->has_last_result ? st->last_order_id : "",
        .voice = s->voice,
    };
    if (st->packing_index < st->line_count) {
        const app_backend_line_t *line = &st->lines[st->packing_index];
        view.item_sku = line->sku;
        view.item_name = line->name;
        view.item_variant = line->variant;
        view.item_qty = line->qty;
    }
    if (st->has_inspection) {
        for (uint8_t i = 0; i < st->line_count; ++i) {
            view.units_required += st->lines[i].qty;
            view.units_verified += st->lines[i].seen < st->lines[i].qty ? st->lines[i].seen
                                                                        : st->lines[i].qty;
        }
        if (!st->inspection_passed) {
            build_problem(s);
            view.inspection_problem = s->problem;
        }
    }
    if (s->local_alert[0]) {
        view.alert_code = "device";
        view.alert_message = s->local_alert;
    }
    app_ui_show(ui, &view);
}

/* ---------------- backend calls (worker task only) ---------------- */

static void set_local_alert(struct app_session *s, const char *message)
{
    snprintf(s->local_alert, sizeof(s->local_alert), "%s", message ? message : "");
}

/* Apply the result of any backend call and redraw. */
static void after_call(struct app_session *s, esp_err_t err, const char *what)
{
    if (err == ESP_OK) {
        s->have_state = true;
        s->offline = false;
        set_local_alert(s, NULL);
    } else if (err == ESP_ERR_INVALID_STATE) {
        set_local_alert(s, "Not possible right now");   /* 409: stage moved on or busy */
        s->next_poll_us = 0;                             /* refresh at once */
    } else if (err == ESP_ERR_INVALID_SIZE || err == ESP_ERR_INVALID_ARG) {
        set_local_alert(s, "Photo rejected, try again");
    } else {
        ESP_LOGW(TAG, "%s failed: %s", what, esp_err_to_name(err));
        s->offline = true;
        set_local_alert(s, "Server unreachable");
    }
    render(s);
}

static void poll_state(struct app_session *s)
{
    const uint32_t before = s->state.version;
    const bool was_offline = s->offline || !s->have_state;
    esp_err_t err = app_backend_get_state(s->backend, &s->state);
    if (err == ESP_OK) {
        s->have_state = true;
        s->offline = false;
        if (was_offline || s->state.version != before) {
            if (was_offline) {
                set_local_alert(s, NULL);
            }
            render(s);
        }
    } else if (!s->offline) {
        ESP_LOGW(TAG, "poll failed: %s", esp_err_to_name(err));
        s->offline = true;
        render(s);
    }
    s->next_poll_us = now_us() + 1000LL * (s->offline ? OFFLINE_POLL_MS : POLL_INTERVAL_MS);
}

static void send_photo(struct app_session *s, bool inspection)
{
    if (!s->camera) {
        set_local_alert(s, "No camera attached");
        render(s);
        return;
    }
    s->busy = true;
    render(s);
    app_camera_photo_t photo = {0};
    esp_err_t err = app_camera_capture(s->camera, inspection ? APP_CAMERA_SHOT_PARCEL
                                                             : APP_CAMERA_SHOT_LABEL, &photo);
    if (err != ESP_OK) {
        s->busy = false;
        set_local_alert(s, "Camera failed, try again");
        render(s);
        return;
    }
    const app_backend_photo_t upload = {.data = photo.data, .len = photo.len};
    err = inspection ? app_backend_post_inspection(s->backend, &upload, 1, &s->state)
                     : app_backend_post_label(s->backend, &upload, &s->state);
    app_camera_release(s->camera, &photo);
    s->busy = false;
    after_call(s, err, inspection ? "inspect" : "label");
}

/* The template scene has one button that sends TALK_START: treat it as "do the obvious
 * next thing" so the whole flow can be demoed before the real screen exists. */
static app_ui_action_t one_button_action(const struct app_session *s)
{
    switch (ui_stage(s)) {
    case APP_UI_STAGE_PACKING:
        return s->state.packing_done ? APP_UI_ACTION_INSPECT : APP_UI_ACTION_NEXT;
    case APP_UI_STAGE_INSPECTION:
        return APP_UI_ACTION_INSPECT;
    default:
        return APP_UI_ACTION_SCAN_LABEL;
    }
}

static void handle_action(struct app_session *s, app_ui_action_t action)
{
    if (action == APP_UI_ACTION_TALK_START || action == APP_UI_ACTION_TALK_STOP) {
        action = one_button_action(s);
    }
    if (s->busy) {
        return;   /* one photo/inspection at a time; the screen shows a spinner */
    }
    switch (action) {
    case APP_UI_ACTION_SCAN_LABEL:
        send_photo(s, false);
        break;
    case APP_UI_ACTION_INSPECT:
        send_photo(s, true);
        break;
    case APP_UI_ACTION_NEXT:
        after_call(s, app_backend_post_action(s->backend, APP_BACKEND_ACTION_NEXT, &s->state), "next");
        break;
    case APP_UI_ACTION_REPEAT:
        after_call(s, app_backend_post_action(s->backend, APP_BACKEND_ACTION_REPEAT, &s->state), "repeat");
        break;
    case APP_UI_ACTION_ABORT:
        after_call(s, app_backend_post_action(s->backend, APP_BACKEND_ACTION_ABORT, &s->state), "abort");
        break;
    default:
        break;
    }
}

/* ---------------- voice (one long-lived channel per station) ---------------- */

static void try_join_voice(struct app_session *s)
{
    s->next_voice_us = now_us() + 1000LL * VOICE_RETRY_MS;
    if (!s->agora || s->voice != APP_UI_VOICE_OFF || s->offline || !s->have_state) {
        return;
    }
    esp_err_t err = app_backend_get_voice(s->backend, &s->join);
    if (err == ESP_OK) {
        err = app_agora_join(s->agora, &s->join);
    }
    memset(s->join.token, 0, sizeof(s->join.token));
    if (err == ESP_OK) {
        s->voice = APP_UI_VOICE_CONNECTING;
    } else {
        ESP_LOGW(TAG, "voice join failed: %s (retry in %d s)", esp_err_to_name(err),
                 VOICE_RETRY_MS / 1000);
    }
    render(s);
}

static void handle_agora(struct app_session *s, app_agora_state_t state, esp_err_t reason)
{
    switch (state) {
    case APP_AGORA_STATE_JOINED:
        s->voice = APP_UI_VOICE_ON;
        break;
    case APP_AGORA_STATE_JOINING:
        s->voice = APP_UI_VOICE_CONNECTING;
        break;
    case APP_AGORA_STATE_FAILED:
        ESP_LOGW(TAG, "voice lost: %s", esp_err_to_name(reason));
        app_agora_leave(s->agora);
        s->voice = APP_UI_VOICE_OFF;
        s->next_voice_us = now_us() + 1000LL * VOICE_RETRY_MS;
        break;
    case APP_AGORA_STATE_IDLE:
        s->voice = APP_UI_VOICE_OFF;
        break;
    }
    render(s);
}

/* ---------------- worker task ---------------- */

static void session_task(void *arg)
{
    struct app_session *s = arg;
    session_event_t event;
    for (;;) {
        const int64_t now = now_us();
        int64_t wait_us = s->next_poll_us - now;
        if (s->voice == APP_UI_VOICE_OFF && s->next_voice_us - now < wait_us) {
            wait_us = s->next_voice_us - now;
        }
        const TickType_t wait = wait_us > 0 ? pdMS_TO_TICKS(wait_us / 1000) : 0;
        if (xQueueReceive(s->queue, &event, wait) == pdTRUE) {
            switch (event.kind) {
            case EVT_UI_ACTION:
                handle_action(s, event.action);
                break;
            case EVT_OVERRIDE:
                if (!s->busy) {
                    after_call(s, app_backend_post_override(s->backend, event.pin, &s->state), "override");
                }
                memset(event.pin, 0, sizeof(event.pin));
                break;
            case EVT_AGORA_STATE:
                handle_agora(s, event.agora.state, event.agora.reason);
                break;
            case EVT_REMOTE_SPEAKING:
                break;   /* voice indicator could pulse here; the backend drives content */
            }
        }
        if (now_us() >= s->next_poll_us) {
            poll_state(s);
        }
        if (s->voice == APP_UI_VOICE_OFF && now_us() >= s->next_voice_us) {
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
        ESP_LOGW(TAG, "camera unavailable; photo actions disabled");
        s->camera = NULL;
    }
    const app_agora_callbacks_t agora_callbacks = {
        .on_state = on_agora_state,
        .on_remote_speaking = on_remote_speaking,
        .ctx = s,
    };
    if (app_agora_create(&agora_callbacks, &s->agora) != ESP_OK) {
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
    return (app_ui_callbacks_t) {.on_action = on_ui_action, .on_override = on_override, .ctx = handle};
}

void app_session_attach_ui(app_session_handle_t handle, app_ui_handle_t ui)
{
    if (handle) {
        atomic_store(&handle->ui, ui);
    }
}
