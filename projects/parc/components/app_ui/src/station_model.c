// SPDX-License-Identifier: Apache-2.0
/* Screen model for the backend-owned packing workflow. See station_model.h. */

#include "station_model.h"

#include <stdio.h>
#include <string.h>

static void copy_text(char *dst, size_t size, const char *src)
{
    if (size) {
        snprintf(dst, size, "%s", src ? src : "");
    }
}

static void request(sm_t *m, app_ui_request_t r, bool shows_working)
{
    if (m->request_count < SM_MAX_REQUESTS) {
        m->requests[m->request_count++] = r;
    }
    if (shows_working) {
        m->pending = true;
        m->pending_req = r;
    }
}

/* ------------------------------------------------------------------ */
/* JSON name mapping (shared with app_session)                        */
/* ------------------------------------------------------------------ */

app_ui_alert_t app_ui_alert_from_code(const char *code)
{
    static const struct {
        const char *code;
        app_ui_alert_t alert;
    } map[] = {
        {"unreadable_label", APP_UI_ALERT_UNREADABLE_LABEL},
        {"unknown_order", APP_UI_ALERT_UNKNOWN_ORDER},
        {"cancelled", APP_UI_ALERT_CANCELLED},
        {"duplicate", APP_UI_ALERT_DUPLICATE},
        {"mismatch", APP_UI_ALERT_MISMATCH},
        {"inspection_failed", APP_UI_ALERT_INSPECTION_FAILED},
        {"wrong_pin", APP_UI_ALERT_WRONG_PIN},
        {"vision_error", APP_UI_ALERT_VISION_ERROR},
    };
    if (!code || !code[0]) {
        return APP_UI_ALERT_NONE;
    }
    for (size_t i = 0; i < sizeof(map) / sizeof(map[0]); ++i) {
        if (strcmp(code, map[i].code) == 0) {
            return map[i].alert;
        }
    }
    return APP_UI_ALERT_OTHER;
}

app_ui_stage_t app_ui_stage_from_name(const char *name)
{
    if (name && strcmp(name, "packing") == 0) {
        return APP_UI_STAGE_PACKING;
    }
    if (name && strcmp(name, "inspection") == 0) {
        return APP_UI_STAGE_INSPECTION;
    }
    if (name && strcmp(name, "final_scan") == 0) {
        return APP_UI_STAGE_FINAL_SCAN;
    }
    return APP_UI_STAGE_SCAN_LABEL;
}

/* ------------------------------------------------------------------ */
/* derived views                                                      */
/* ------------------------------------------------------------------ */

const app_ui_line_t *sm_line_for_sku(const app_ui_station_t *st, const char *sku)
{
    const uint8_t n = st->line_count < APP_UI_MAX_LINES ? st->line_count : APP_UI_MAX_LINES;
    for (uint8_t i = 0; i < n; ++i) {
        if (strcmp(st->lines[i].sku, sku) == 0) {
            return &st->lines[i];
        }
    }
    return NULL;
}

sm_qa_kind_t sm_qa_kind(const app_ui_station_t *st)
{
    if (st->inspection_passed) {
        return SM_QA_PASS;
    }
    if (st->unexpected[0]) {
        return SM_QA_WRONG;
    }
    bool extra = false;
    for (uint8_t i = 0; i < st->check_count; ++i) {
        if (st->checks[i].seen < st->checks[i].expected) {
            return SM_QA_MISSING;
        }
        extra |= st->checks[i].seen > st->checks[i].expected;
    }
    if (extra) {
        return SM_QA_EXTRA;
    }
    return SM_QA_UNSURE; /* counts match but the backend failed it: confidence / photo */
}

static bool is_label_alert(app_ui_alert_t a)
{
    return a == APP_UI_ALERT_UNREADABLE_LABEL || a == APP_UI_ALERT_UNKNOWN_ORDER ||
           a == APP_UI_ALERT_CANCELLED || a == APP_UI_ALERT_DUPLICATE ||
           a == APP_UI_ALERT_MISMATCH || a == APP_UI_ALERT_OTHER;
}

sm_screen_t sm_screen(const sm_t *m)
{
    const app_ui_station_t *st = &m->st;
    if (!m->have_state) {
        return SCR_CONNECTING;
    }
    if (m->pin_open) {
        return SCR_PIN;
    }
    if (m->pending) {
        return SCR_WORKING;
    }
    switch (st->stage) {
    case APP_UI_STAGE_SCAN_LABEL:
        if (is_label_alert(st->alert) && m->alert_dismissed_version != st->version) {
            return SCR_LABEL_ALERT;
        }
        if (st->has_last_result && strcmp(m->done_dismissed, st->last_order_id) != 0) {
            return SCR_DONE;
        }
        return SCR_IDLE;
    case APP_UI_STAGE_PACKING:
        if (st->pack_index == 0 && strcmp(m->acked_order, st->order_id) != 0) {
            return SCR_ORDER;
        }
        return st->pack_index >= st->line_count ? SCR_PACKED : SCR_PACK;
    case APP_UI_STAGE_INSPECTION:
        if (st->busy) {
            return SCR_ANALYSING;
        }
        if (st->alert == APP_UI_ALERT_VISION_ERROR || !st->has_inspection) {
            return SCR_VISION_ERROR;
        }
        return SCR_QA;
    case APP_UI_STAGE_FINAL_SCAN:
        if (is_label_alert(st->alert)) {
            return SCR_SEAL_ALERT;
        }
        if (st->has_inspection && st->inspection_passed && !st->overridden &&
            !(strcmp(m->qa_ack_order, st->order_id) == 0 && m->qa_ack_attempt == st->attempt)) {
            return SCR_QA;
        }
        return SCR_READY_SEAL;
    }
    return SCR_IDLE;
}

int sm_stage_index(const sm_t *m)
{
    switch (sm_screen(m)) {
    case SCR_PACK:
    case SCR_PACKED:
        return 1;
    case SCR_ANALYSING:
    case SCR_VISION_ERROR:
    case SCR_QA:
    case SCR_PIN:
        return 2;
    case SCR_READY_SEAL:
    case SCR_SEAL_ALERT:
        return 3;
    case SCR_DONE:
        return 4;
    case SCR_WORKING:
        if (m->pending_req == APP_UI_REQ_INSPECT || m->pending_req == APP_UI_REQ_OVERRIDE) {
            return 2;
        }
        return m->st.stage == APP_UI_STAGE_FINAL_SCAN ? 3 : 0;
    default:
        return 0;
    }
}

/* ------------------------------------------------------------------ */
/* events                                                             */
/* ------------------------------------------------------------------ */

void sm_init(sm_t *m)
{
    memset(m, 0, sizeof(*m));
    m->alert_dismissed_version = UINT32_MAX;
}

static void remember_order(sm_t *m)
{
    const app_ui_station_t *st = &m->st;
    sm_summary_t *s = &m->summary;
    if (!st->has_order) {
        return;
    }
    if (strcmp(s->order_id, st->order_id) != 0) {
        memset(s, 0, sizeof(*s));
        copy_text(s->order_id, sizeof(s->order_id), st->order_id);
    }
    s->line_count = st->line_count;
    memcpy(s->lines, st->lines, sizeof(s->lines));
    if (st->has_inspection) {
        s->check_count = st->check_count;
        memcpy(s->checks, st->checks, sizeof(s->checks));
        s->attempts = st->attempt;
        s->overridden = st->overridden;
    }
}

bool sm_set_state(sm_t *m, const app_ui_station_t *state)
{
    m->request_count = 0;
    if (m->have_state && state->version == m->st.version) {
        return false;
    }
    m->st = *state;
    m->have_state = true;
    m->pending = false;
    remember_order(m);
    if (m->st.has_last_result && strcmp(m->st.last_order_id, m->summary.order_id) == 0) {
        m->summary.recorded = true;
        m->summary.overridden = m->st.last_overridden;
    }
    /* Wrong PIN: back to the pad with the error; anything else closes it. */
    if (m->st.alert == APP_UI_ALERT_WRONG_PIN && m->st.stage == APP_UI_STAGE_INSPECTION) {
        m->pin_open = true;
        m->pin[0] = '\0';
    } else if (m->st.stage != APP_UI_STAGE_INSPECTION) {
        m->pin_open = false;
    }
    return true;
}

bool sm_request_failed(sm_t *m, app_ui_request_t req, const char *message)
{
    m->request_count = 0;
    (void)req;
    m->pending = false;
    copy_text(m->toast, sizeof(m->toast), message && message[0] ? message : "Request failed. Try again.");
    m->toast_left_ms = SM_TOAST_MS;
    return true;
}

bool sm_tick(sm_t *m, uint32_t elapsed_ms)
{
    m->request_count = 0;
    if (m->have_state && m->st.has_order && !m->summary.recorded) {
        m->summary.elapsed_ms += elapsed_ms;
    }
    if (m->toast_left_ms) {
        m->toast_left_ms = elapsed_ms >= m->toast_left_ms ? 0 : m->toast_left_ms - elapsed_ms;
        if (!m->toast_left_ms) {
            m->toast[0] = '\0';
            return true;
        }
    }
    return false;
}

static bool pin_touch(sm_t *m, sm_touch_t t, int digit)
{
    const size_t len = strlen(m->pin);
    switch (t) {
    case SM_T_PIN_DIGIT:
        if (len < SM_PIN_MAX && digit >= 0 && digit <= 9) {
            m->pin[len] = (char)('0' + digit);
            m->pin[len + 1] = '\0';
            return true;
        }
        return false;
    case SM_T_PIN_BACK:
        if (len) {
            m->pin[len - 1] = '\0';
            return true;
        }
        return false;
    case SM_T_PIN_OK:
        if (!len) {
            return false;
        }
        copy_text(m->pin_sent, sizeof(m->pin_sent), m->pin);
        m->pin[0] = '\0';
        m->pin_open = false;
        request(m, APP_UI_REQ_OVERRIDE, true);
        return true;
    case SM_T_PIN_CANCEL:
        m->pin[0] = '\0';
        m->pin_open = false;
        return true;
    default:
        return false;
    }
}

bool sm_touch(sm_t *m, sm_touch_t t, int digit)
{
    m->request_count = 0;
    const app_ui_station_t *st = &m->st;
    switch (sm_screen(m)) {
    case SCR_IDLE:
    case SCR_READY_SEAL:
        if (t == SM_T_ST_FULL) {
            request(m, APP_UI_REQ_CAPTURE_LABEL, true);
            return true;
        }
        return false;
    case SCR_LABEL_ALERT:
        if (t == SM_T_ST_LEFT) {
            m->alert_dismissed_version = st->version;
            return true;
        }
        if (t == SM_T_ST_RIGHT) {
            request(m, APP_UI_REQ_CAPTURE_LABEL, true);
            return true;
        }
        return false;
    case SCR_ORDER:
        if (t == SM_T_ORDER_START) {
            copy_text(m->acked_order, sizeof(m->acked_order), st->order_id);
            return true;
        }
        if (t == SM_T_ORDER_CANCEL) {
            request(m, APP_UI_REQ_ABORT, true);
            return true;
        }
        return false;
    case SCR_PACK:
        if (t == SM_T_PACK_NEXT) {
            request(m, APP_UI_REQ_NEXT, false);
            return true;
        }
        if (t == SM_T_PACK_REPEAT) {
            request(m, APP_UI_REQ_REPEAT, false);
            return true;
        }
        return false;
    case SCR_PACKED:
    case SCR_VISION_ERROR:
        if (t == SM_T_ST_LEFT) {
            request(m, APP_UI_REQ_ABORT, true);
            return true;
        }
        if (t == SM_T_ST_RIGHT) {
            request(m, APP_UI_REQ_INSPECT, true);
            return true;
        }
        return false;
    case SCR_QA:
        if (st->inspection_passed) {
            if (t == SM_T_QA_RIGHT) {
                copy_text(m->qa_ack_order, sizeof(m->qa_ack_order), st->order_id);
                m->qa_ack_attempt = st->attempt;
                return true;
            }
            return false;
        }
        if (t == SM_T_QA_LEFT) {
            m->pin_open = true;
            m->pin[0] = '\0';
            return true;
        }
        if (t == SM_T_QA_RIGHT) {
            request(m, APP_UI_REQ_INSPECT, true);
            return true;
        }
        return false;
    case SCR_PIN:
        return pin_touch(m, t, digit);
    case SCR_SEAL_ALERT:
        if (st->alert == APP_UI_ALERT_MISMATCH || st->alert == APP_UI_ALERT_UNREADABLE_LABEL) {
            if (t == SM_T_ST_LEFT) {
                request(m, APP_UI_REQ_ABORT, true);
                return true;
            }
            if (t == SM_T_ST_RIGHT) {
                request(m, APP_UI_REQ_CAPTURE_LABEL, true);
                return true;
            }
            return false;
        }
        if (t == SM_T_ST_FULL) {
            request(m, APP_UI_REQ_ABORT, true);
            return true;
        }
        return false;
    case SCR_DONE:
        if (t == SM_T_DONE_NEXT) {
            copy_text(m->done_dismissed, sizeof(m->done_dismissed), st->last_order_id);
            return true;
        }
        return false;
    default:
        return false;
    }
}
