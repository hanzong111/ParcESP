// SPDX-License-Identifier: Apache-2.0
/*
 * app_ui controller: owns the ParcESP packing-station screen.
 *
 *   touch (render task) ─────────────────────┐
 *   app_ui_station_set_state (any task) ──┐  │
 *   app_ui_station_request_failed (any) ──┴──┴─▶ pump timer (render task, 50 ms)
 *                                                  │ station_model (which screen)
 *                                                  │ station_view (scene setters)
 *                                                  └▶ on_request / on_action callbacks
 *
 * The backend owns the workflow; this controller only draws its state and forwards
 * the packer's taps as requests. Only the render task touches the model and scene.
 * Other tasks copy data into a mailbox under a short spinlock.
 */

#include "app_ui.h"
#include "app_ui_sim.h"
#include "app_ui_station.h"

#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bundle_gsp.h"
#include "buzz.h"
#include "station_model.h"
#include "station_view.h"

#define PUMP_PERIOD_MS 50
#define MESSAGE_LEN 96

struct app_ui {
    esp_gsp_handle_t ui;
    app_ui_callbacks_t callbacks;

    /* Written from any task. */
    _Atomic int status;
    atomic_bool status_dirty;
    atomic_flag lock;

    /* Guarded by lock. Only the newest state matters, so one slot is enough. */
    char message[MESSAGE_LEN];
    bool message_dirty;
    app_ui_station_t incoming;
    bool incoming_ready;
    bool failure_ready;
    app_ui_request_t failure_request;
    char failure_message[MESSAGE_LEN];
    char pin[SM_PIN_MAX + 1];

    /* Render task only. */
    sm_t model;
    char session_message[MESSAGE_LEN];
    char shown_toast[MESSAGE_LEN];
    app_ui_request_cb_t request_cb;
    void *request_ctx;
    app_ui_sim_cb_t sim_cb;
    void *sim_ctx;
    app_ui_sim_choices_t sim;
    bool sim_attached;
    bool sim_open;
    void *pump;
    uint32_t orders_done;
    char last_counted[24];
    buzz_t buzz;              /* mascot; decoration only */
    esp_gsp_err_t last_error;
};

static void remember_error(struct app_ui *state, esp_gsp_err_t err)
{
    if (err != ESP_GSP_OK) {
        state->last_error = err;
    }
}

static void lock(struct app_ui *state)
{
    while (atomic_flag_test_and_set_explicit(&state->lock, memory_order_acquire)) {
        /* Critical sections are a single memcpy long. */
    }
}

static void unlock(struct app_ui *state)
{
    atomic_flag_clear_explicit(&state->lock, memory_order_release);
}

/* ------------------------------------------------------------------ */
/* model → screen → requests                                          */
/* ------------------------------------------------------------------ */

static void render_toast(struct app_ui *state)
{
    const char *want = state->model.toast[0] ? state->model.toast : state->session_message;
    if (strcmp(want, state->shown_toast) != 0) {
        snprintf(state->shown_toast, sizeof(state->shown_toast), "%s", want);
        remember_error(state, sv_render_toast(state->ui, state->shown_toast));
    }
}

/* After any model call: redraw if needed, then hand requests to app_session. */
static void after_model(struct app_ui *state, bool changed)
{
    sm_t *m = &state->model;
    if (m->st.has_last_result && strcmp(state->last_counted, m->st.last_order_id) != 0) {
        snprintf(state->last_counted, sizeof(state->last_counted), "%s", m->st.last_order_id);
        state->orders_done++;
    }
    if (changed) {
        remember_error(state, sv_render(state->ui, m));
        render_toast(state);
        buzz_instance_t instance;
        buzz_mood_t mood;
        sv_buzz_pick(m, &instance, &mood);
        remember_error(state, buzz_set(&state->buzz, state->ui, instance, mood));
    }
    if (m->request_count == 0) {
        return;
    }
    /* Copy first: a handler may synchronously push a new state. */
    app_ui_request_t requests[SM_MAX_REQUESTS];
    const uint8_t count = m->request_count;
    memcpy(requests, m->requests, sizeof(requests[0]) * count);
    m->request_count = 0;
    for (uint8_t i = 0; i < count; ++i) {
        if (requests[i] == APP_UI_REQ_OVERRIDE) {
            lock(state);
            memcpy(state->pin, m->pin_sent, sizeof(state->pin));
            unlock(state);
        }
        if (state->request_cb) {
            state->request_cb(requests[i], state->request_ctx);
        } else {
            sm_request_failed(m, requests[i], "Not connected to the packing server.");
            remember_error(state, sv_render(state->ui, m));
            render_toast(state);
        }
    }
}

static void pump(esp_gsp_handle_t ui, void *ctx)
{
    (void)ui;
    struct app_ui *state = ctx;
    app_ui_station_t incoming;
    bool have_state;
    bool have_failure;
    app_ui_request_t failure_request = APP_UI_REQ_CAPTURE_LABEL;
    char failure_message[MESSAGE_LEN];
    char message[MESSAGE_LEN];
    bool message_dirty;

    lock(state);
    have_state = state->incoming_ready;
    if (have_state) {
        incoming = state->incoming;
        state->incoming_ready = false;
    }
    have_failure = state->failure_ready;
    if (have_failure) {
        failure_request = state->failure_request;
        memcpy(failure_message, state->failure_message, sizeof(failure_message));
        state->failure_ready = false;
    }
    message_dirty = state->message_dirty;
    if (message_dirty) {
        memcpy(message, state->message, sizeof(message));
        state->message_dirty = false;
    }
    unlock(state);

    if (have_state) {
        after_model(state, sm_set_state(&state->model, &incoming));
    }
    if (have_failure) {
        after_model(state, sm_request_failed(&state->model, failure_request, failure_message));
    }
    after_model(state, sm_tick(&state->model, PUMP_PERIOD_MS));

    if (atomic_exchange(&state->status_dirty, false)) {
        const app_ui_status_t status = (app_ui_status_t)atomic_load(&state->status);
        remember_error(state, sv_render_voice(state->ui, status));
        remember_error(state, buzz_set_speaking(&state->buzz, state->ui,
                                                status == APP_UI_STATUS_SPEAKING));
    }
    remember_error(state, buzz_tick(&state->buzz, state->ui, PUMP_PERIOD_MS));
    if (message_dirty) {
        memcpy(state->session_message, message, sizeof(message));
        render_toast(state);
    }
}

/* ------------------------------------------------------------------ */
/* touch                                                              */
/* ------------------------------------------------------------------ */

static void emit_talk_toggle(struct app_ui *state)
{
    if (!state->callbacks.on_action) {
        return;
    }
    const app_ui_status_t status = (app_ui_status_t)atomic_load(&state->status);
    const bool idle = status == APP_UI_STATUS_IDLE || status == APP_UI_STATUS_ERROR;
    state->callbacks.on_action(idle ? APP_UI_ACTION_TALK_START : APP_UI_ACTION_TALK_STOP,
                               state->callbacks.ctx);
}

static const struct {
    bool (*is)(const esp_gsp_event_t *event);
    sm_touch_t touch;
    int digit;
} touch_map[] = {
    {gsp_parc_event_is_st_full, SM_T_ST_FULL, 0},
    {gsp_parc_event_is_st_left, SM_T_ST_LEFT, 0},
    {gsp_parc_event_is_st_right, SM_T_ST_RIGHT, 0},
    {gsp_parc_event_is_or_start, SM_T_ORDER_START, 0},
    {gsp_parc_event_is_or_cancel, SM_T_ORDER_CANCEL, 0},
    {gsp_parc_event_is_pk_repeat, SM_T_PACK_REPEAT, 0},
    {gsp_parc_event_is_pk_next, SM_T_PACK_NEXT, 0},
    {gsp_parc_event_is_qa_left, SM_T_QA_LEFT, 0},
    {gsp_parc_event_is_qa_right, SM_T_QA_RIGHT, 0},
    {gsp_parc_event_is_dn_next, SM_T_DONE_NEXT, 0},
    {gsp_parc_event_is_pin_back, SM_T_PIN_BACK, 0},
    {gsp_parc_event_is_pin_ok, SM_T_PIN_OK, 0},
    {gsp_parc_event_is_pin_cancel, SM_T_PIN_CANCEL, 0},
    {gsp_parc_event_is_pin_0, SM_T_PIN_DIGIT, 0},
    {gsp_parc_event_is_pin_1, SM_T_PIN_DIGIT, 1},
    {gsp_parc_event_is_pin_2, SM_T_PIN_DIGIT, 2},
    {gsp_parc_event_is_pin_3, SM_T_PIN_DIGIT, 3},
    {gsp_parc_event_is_pin_4, SM_T_PIN_DIGIT, 4},
    {gsp_parc_event_is_pin_5, SM_T_PIN_DIGIT, 5},
    {gsp_parc_event_is_pin_6, SM_T_PIN_DIGIT, 6},
    {gsp_parc_event_is_pin_7, SM_T_PIN_DIGIT, 7},
    {gsp_parc_event_is_pin_8, SM_T_PIN_DIGIT, 8},
    {gsp_parc_event_is_pin_9, SM_T_PIN_DIGIT, 9},
};

static void render_sim(struct app_ui *state)
{
    remember_error(state, sv_render_sim(state->ui, state->sim_attached, state->sim_open,
                                        &state->sim));
}

/* Simulator sheet buttons. Returns true when the event belonged to the sheet. */
static bool handle_sim_touch(struct app_ui *state, const esp_gsp_event_t *event)
{
    typedef bool (*is_fn)(const esp_gsp_event_t *);
    static const is_fn label_btn[] = {
        gsp_parc_event_is_sim_lbl_0, gsp_parc_event_is_sim_lbl_1, gsp_parc_event_is_sim_lbl_2,
        gsp_parc_event_is_sim_lbl_3, gsp_parc_event_is_sim_lbl_4,
    };
    static const is_fn qa_btn[] = {
        gsp_parc_event_is_sim_qa_0, gsp_parc_event_is_sim_qa_1, gsp_parc_event_is_sim_qa_2,
        gsp_parc_event_is_sim_qa_3, gsp_parc_event_is_sim_qa_4,
    };
    static const is_fn seal_btn[] = {
        gsp_parc_event_is_sim_seal_0, gsp_parc_event_is_sim_seal_1,
        gsp_parc_event_is_sim_seal_2,
    };
    static const is_fn fail_btn[] = {
        gsp_parc_event_is_sim_fail_0, gsp_parc_event_is_sim_fail_1,
        gsp_parc_event_is_sim_fail_2,
    };
#define FIND(table, field, type)                                      \
    for (unsigned i = 0; i < sizeof(table) / sizeof(table[0]); ++i) { \
        if (table[i](event)) {                                        \
            state->sim.field = (type)i;                               \
            render_sim(state);                                        \
            if (state->sim_cb) {                                      \
                state->sim_cb(APP_UI_SIM_EVENT_CHOICES_CHANGED,       \
                              state->sim_ctx);                        \
            }                                                         \
            return true;                                              \
        }                                                             \
    }

    if (gsp_parc_event_is_sim_sheet_bg(event)) {
        return true; /* swallow taps on the sheet background */
    }
    const bool open = gsp_parc_event_is_sim_open(event);
    if (open || gsp_parc_event_is_sim_close(event)) {
        if (state->sim_attached) {
            state->sim_open = open;
            render_sim(state);
        }
        return true;
    }
    if (!state->sim_attached) {
        return false;
    }
    FIND(label_btn, label, app_ui_sim_label_t)
    FIND(qa_btn, qa, app_ui_sim_qa_t)
    FIND(seal_btn, seal, app_ui_sim_seal_t)
    FIND(fail_btn, fail, app_ui_sim_fail_t)
#undef FIND
    return false;
}

static void on_touch(esp_gsp_handle_t ui, const esp_gsp_event_t *event, void *ctx)
{
    (void)ui;
    struct app_ui *state = ctx;
    if (gsp_parc_event_is_talk(event)) {
        emit_talk_toggle(state);
        return;
    }
    if (handle_sim_touch(state, event)) {
        return;
    }
    for (unsigned i = 0; i < sizeof(touch_map) / sizeof(touch_map[0]); ++i) {
        if (touch_map[i].is(event)) {
            after_model(state, sm_touch(&state->model, touch_map[i].touch, touch_map[i].digit));
            return;
        }
    }
}

/* ------------------------------------------------------------------ */
/* app_ui.h                                                           */
/* ------------------------------------------------------------------ */

esp_gsp_err_t app_ui_create(esp_gsp_handle_t ui, const app_ui_callbacks_t *callbacks,
                            app_ui_handle_t *out_handle)
{
    if (!out_handle) {
        return ESP_GSP_ERR_INVALID_ARG;
    }
    *out_handle = NULL;
    if (!ui) {
        return ESP_GSP_ERR_INVALID_ARG;
    }
    struct app_ui *state = calloc(1, sizeof(*state));
    if (!state) {
        return ESP_GSP_ERR_NO_MEM;
    }
    state->ui = ui;
    if (callbacks) {
        state->callbacks = *callbacks;
    }
    atomic_init(&state->status, APP_UI_STATUS_IDLE);
    atomic_init(&state->status_dirty, false);
    atomic_flag_clear(&state->lock);
    sm_init(&state->model);

    remember_error(state, sv_render(ui, &state->model));
    remember_error(state, sv_render_voice(ui, APP_UI_STATUS_IDLE));
    remember_error(state, sv_render_toast(ui, NULL));
    remember_error(state, sv_render_sim(ui, false, false, NULL));
    buzz_init(&state->buzz);
    remember_error(state, buzz_set(&state->buzz, ui, BUZZ_BIG, BUZZ_SLEEPY));
    esp_gsp_err_t err = state->last_error;
    if (err == ESP_GSP_OK) {
        state->pump = esp_gsp_timer_create(ui, PUMP_PERIOD_MS, pump, state);
        err = state->pump ? ESP_GSP_OK : ESP_GSP_ERR_NO_MEM;
    }
    if (err == ESP_GSP_OK) {
        /* Publish only a fully initialized context; dispatch may start now. */
        err = esp_gsp_on_event(ui, on_touch, state);
    }
    if (err != ESP_GSP_OK) {
        if (state->pump) {
            esp_gsp_timer_delete(ui, state->pump);
        }
        free(state);
        return err;
    }
    *out_handle = state;
    return ESP_GSP_OK;
}

esp_gsp_err_t app_ui_set_status(app_ui_handle_t handle, app_ui_status_t status)
{
    if (!handle || status < APP_UI_STATUS_IDLE || status > APP_UI_STATUS_ERROR) {
        return ESP_GSP_ERR_INVALID_ARG;
    }
    atomic_store(&handle->status, (int)status);
    atomic_store(&handle->status_dirty, true);
    return ESP_GSP_OK;
}

esp_gsp_err_t app_ui_set_message(app_ui_handle_t handle, const char *utf8)
{
    if (!handle) {
        return ESP_GSP_ERR_INVALID_ARG;
    }
    lock(handle);
    snprintf(handle->message, sizeof(handle->message), "%s", utf8 ? utf8 : "");
    handle->message_dirty = true;
    unlock(handle);
    return ESP_GSP_OK;
}

esp_gsp_err_t app_ui_read(app_ui_handle_t handle, app_ui_snapshot_t *out_snapshot)
{
    if (!handle || !out_snapshot) {
        return ESP_GSP_ERR_INVALID_ARG;
    }
    *out_snapshot = (app_ui_snapshot_t) {
        .status = (app_ui_status_t)atomic_load(&handle->status),
        .count = handle->orders_done,
        .celebrating = false,
        .last_error = handle->last_error,
    };
    return ESP_GSP_OK;
}

esp_gsp_err_t app_ui_destroy(app_ui_handle_t *handle)
{
    if (!handle) {
        return ESP_GSP_ERR_INVALID_ARG;
    }
    struct app_ui *state = *handle;
    if (!state) {
        return ESP_GSP_OK;
    }
    esp_gsp_err_t err = esp_gsp_on_event(state->ui, NULL, NULL);
    if (err != ESP_GSP_OK) {
        return err;
    }
    if (state->pump) {
        err = esp_gsp_timer_delete(state->ui, state->pump);
        if (err != ESP_GSP_OK) {
            return err;
        }
        state->pump = NULL;
    }
    free(state);
    *handle = NULL;
    return ESP_GSP_OK;
}

/* ------------------------------------------------------------------ */
/* app_ui_station.h                                                   */
/* ------------------------------------------------------------------ */

esp_gsp_err_t app_ui_station_set_handler(app_ui_handle_t handle, app_ui_request_cb_t cb,
                                         void *ctx)
{
    if (!handle) {
        return ESP_GSP_ERR_INVALID_ARG;
    }
    handle->request_cb = cb;
    handle->request_ctx = ctx;
    return ESP_GSP_OK;
}

esp_gsp_err_t app_ui_station_set_state(app_ui_handle_t handle, const app_ui_station_t *state)
{
    if (!handle || !state) {
        return ESP_GSP_ERR_INVALID_ARG;
    }
    lock(handle);
    handle->incoming = *state;
    handle->incoming_ready = true;
    unlock(handle);
    return ESP_GSP_OK;
}

esp_gsp_err_t app_ui_station_request_failed(app_ui_handle_t handle, app_ui_request_t request,
                                            const char *message)
{
    if (!handle) {
        return ESP_GSP_ERR_INVALID_ARG;
    }
    lock(handle);
    handle->failure_ready = true;
    handle->failure_request = request;
    snprintf(handle->failure_message, sizeof(handle->failure_message), "%s",
             message ? message : "");
    unlock(handle);
    return ESP_GSP_OK;
}

esp_gsp_err_t app_ui_station_read_pin(app_ui_handle_t handle, char out[9])
{
    if (!handle || !out) {
        return ESP_GSP_ERR_INVALID_ARG;
    }
    lock(handle);
    memcpy(out, handle->pin, SM_PIN_MAX + 1);
    unlock(handle);
    out[SM_PIN_MAX] = '\0';
    return ESP_GSP_OK;
}

/* ------------------------------------------------------------------ */
/* app_ui_sim.h                                                       */
/* ------------------------------------------------------------------ */

esp_gsp_err_t app_ui_sim_attach(app_ui_handle_t handle, app_ui_sim_cb_t cb, void *ctx)
{
    if (!handle) {
        return ESP_GSP_ERR_INVALID_ARG;
    }
    handle->sim_cb = cb;
    handle->sim_ctx = ctx;
    handle->sim_attached = true;
    render_sim(handle);
    return handle->last_error;
}

esp_gsp_err_t app_ui_sim_read(app_ui_handle_t handle, app_ui_sim_choices_t *out)
{
    if (!handle || !out) {
        return ESP_GSP_ERR_INVALID_ARG;
    }
    *out = handle->sim;
    return ESP_GSP_OK;
}

esp_gsp_err_t app_ui_sim_set(app_ui_handle_t handle, const app_ui_sim_choices_t *choices)
{
    if (!handle || !choices) {
        return ESP_GSP_ERR_INVALID_ARG;
    }
    handle->sim = *choices;
    render_sim(handle);
    return ESP_GSP_OK;
}
