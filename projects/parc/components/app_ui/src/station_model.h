// SPDX-License-Identifier: Apache-2.0
#pragma once

/*
 * Screen model: which screen to show for the backend's station state, plus the little
 * state that only the screen owns (request in flight, order overview acknowledged,
 * QA pass acknowledged, PIN pad, stage-5 summary). Pure C: no GSP, no I/O, no clock
 * (time arrives through sm_tick). Owned by the app_ui controller, render task only.
 *
 * It never decides workflow outcomes: stages, verdicts and alerts come from the backend.
 */

#include <stdbool.h>
#include <stdint.h>
#include "app_ui_station.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    SCR_CONNECTING = 0, /* no state received yet */
    SCR_WORKING,        /* request in flight */
    SCR_IDLE,           /* 1: ready to scan label */
    SCR_LABEL_ALERT,    /* 1: unreadable / unknown / cancelled / duplicate */
    SCR_ORDER,          /* 1: order identified (overview) */
    SCR_PACK,           /* 2: one item */
    SCR_PACKED,         /* 2: all items packed → inspect */
    SCR_ANALYSING,      /* 3: vision running */
    SCR_VISION_ERROR,   /* 3: inspection service failed */
    SCR_QA,             /* 3: verdict (fail in INSPECTION, pass before sealing) */
    SCR_PIN,            /* 3: supervisor PIN pad */
    SCR_READY_SEAL,     /* 4: seal and rescan label */
    SCR_SEAL_ALERT,     /* 4: mismatch / cancelled / duplicate */
    SCR_DONE,           /* 5: recorded */
} sm_screen_t;

typedef enum {
    SM_T_ST_FULL = 0,
    SM_T_ST_LEFT,
    SM_T_ST_RIGHT,
    SM_T_ORDER_START,
    SM_T_ORDER_CANCEL,
    SM_T_PACK_REPEAT,
    SM_T_PACK_NEXT,
    SM_T_QA_LEFT,
    SM_T_QA_RIGHT,
    SM_T_DONE_NEXT,
    SM_T_PIN_DIGIT,   /* + digit */
    SM_T_PIN_BACK,
    SM_T_PIN_OK,
    SM_T_PIN_CANCEL,
} sm_touch_t;

/* Kind of QA result for wording; the backend's verdict decides pass/fail. */
typedef enum {
    SM_QA_PASS = 0,
    SM_QA_MISSING,
    SM_QA_WRONG,
    SM_QA_EXTRA,
    SM_QA_UNSURE,    /* failed with low confidence / unclear photo */
} sm_qa_kind_t;

#define SM_PIN_MAX 8
#define SM_UNSURE_BELOW_PCT 60   /* backend default min_inspection_confidence = 0.6 */
#define SM_TOAST_MS 4000
#define SM_MAX_REQUESTS 2

typedef struct {
    char order_id[24];
    uint8_t line_count;
    app_ui_line_t lines[APP_UI_MAX_LINES];
    uint8_t check_count;
    app_ui_check_t checks[APP_UI_MAX_LINES];
    uint8_t attempts;
    bool overridden;
    uint32_t elapsed_ms;    /* first seen → recorded */
    bool recorded;
} sm_summary_t;

typedef struct {
    app_ui_station_t st;
    bool have_state;

    bool pending;
    app_ui_request_t pending_req;

    char acked_order[24];        /* overview dismissed for this order */
    char qa_ack_order[24];       /* QA-pass screen dismissed for (order, attempt) */
    uint8_t qa_ack_attempt;
    char done_dismissed[24];     /* stage-5 screen dismissed for this order */
    uint32_t alert_dismissed_version;

    bool pin_open;
    char pin[SM_PIN_MAX + 1];
    char pin_sent[SM_PIN_MAX + 1];

    char toast[96];
    uint32_t toast_left_ms;

    sm_summary_t summary;

    uint8_t request_count;       /* produced by the last call; controller drains */
    app_ui_request_t requests[SM_MAX_REQUESTS];
} sm_t;

void sm_init(sm_t *m);

/** New backend state. Returns true when the screen must be redrawn. */
bool sm_set_state(sm_t *m, const app_ui_station_t *state);
bool sm_request_failed(sm_t *m, app_ui_request_t request, const char *message);
bool sm_touch(sm_t *m, sm_touch_t touch, int digit);
/** Advance timers (order duration, toast). Returns true when a redraw is needed. */
bool sm_tick(sm_t *m, uint32_t elapsed_ms);

sm_screen_t sm_screen(const sm_t *m);
/** 0..4 = stages 1..5 for the header. */
int sm_stage_index(const sm_t *m);
sm_qa_kind_t sm_qa_kind(const app_ui_station_t *st);
/** Order line for a check (by sku), or NULL. */
const app_ui_line_t *sm_line_for_sku(const app_ui_station_t *st, const char *sku);

#ifdef __cplusplus
}
#endif
