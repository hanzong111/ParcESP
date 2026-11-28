// SPDX-License-Identifier: Apache-2.0
#pragma once

/*
 * app_ui_station — the packing-station screen (FRONTEND part).
 * Contract: docs/parc/interfaces.md § app_ui_station. Changing this header: update
 * interfaces.md in the same commit and tell the team.
 *
 * The backend owns the workflow (docs/parc/interfaces.md § HTTP API). The screen only:
 *   1. draws the latest station state  (app_session copies GET /stations/{id}/state
 *      into app_ui_station_t and calls app_ui_station_set_state), and
 *   2. asks for actions               (on_request → app_session POSTs label / next /
 *      repeat / inspect / override / abort and then pushes the new state).
 * It never decides a verdict or invents a result.
 *
 * Threading: app_ui_station_* calls may come from ANY task; data is copied and applied
 * on the render task within 50 ms. on_request runs on the render task: never block.
 */

#include <stdbool.h>
#include <stdint.h>
#include "app_ui.h"

#ifdef __cplusplus
extern "C" {
#endif

#define APP_UI_MAX_LINES 8   /**< Lines kept from the order (screen lists up to 4). */

/** `stage` in the state JSON. */
typedef enum {
    APP_UI_STAGE_SCAN_LABEL = 0, /**< stage 1 (idle between parcels) */
    APP_UI_STAGE_PACKING,        /**< stage 2 */
    APP_UI_STAGE_INSPECTION,     /**< stage 3, after an attempt */
    APP_UI_STAGE_FINAL_SCAN,     /**< stage 4; stage 5 shows up as last_result */
} app_ui_stage_t;

/** `alert.code` in the state JSON. */
typedef enum {
    APP_UI_ALERT_NONE = 0,
    APP_UI_ALERT_UNREADABLE_LABEL,
    APP_UI_ALERT_UNKNOWN_ORDER,
    APP_UI_ALERT_CANCELLED,
    APP_UI_ALERT_DUPLICATE,
    APP_UI_ALERT_MISMATCH,
    APP_UI_ALERT_INSPECTION_FAILED,
    APP_UI_ALERT_WRONG_PIN,
    APP_UI_ALERT_VISION_ERROR,
    APP_UI_ALERT_OTHER,          /**< unknown code: message is still shown */
} app_ui_alert_t;

typedef struct {
    char sku[24];
    char name[40];
    char variant[32];
    uint8_t qty;
} app_ui_line_t;

/** One entry of inspection.lines (matched to the order by sku). */
typedef struct {
    char sku[24];
    uint8_t expected;
    uint8_t seen;
} app_ui_check_t;

/** Mirror of GET /api/v1/stations/{id}/state (strings truncated to fit). */
typedef struct {
    uint32_t version;
    app_ui_stage_t stage;
    bool busy;                          /**< inspection running */
    char packer[32];

    bool has_order;
    char order_id[24];
    uint8_t line_count;                 /**< total lines (may exceed APP_UI_MAX_LINES) */
    app_ui_line_t lines[APP_UI_MAX_LINES];
    uint8_t pack_index;                 /**< packing.index; == line_count when done */

    bool has_inspection;
    bool inspection_passed;             /**< verdict == "pass" */
    uint8_t confidence_pct;             /**< confidence * 100 */
    uint8_t attempt;
    bool overridden;
    uint8_t check_count;
    app_ui_check_t checks[APP_UI_MAX_LINES];
    char unexpected[64];                /**< first unexpected item, "" if none */
    char notes[96];

    app_ui_alert_t alert;
    char alert_message[128];

    bool has_last_result;               /**< stage 5 finished for last_order_id */
    char last_order_id[24];
    bool last_overridden;
} app_ui_station_t;

/** What the screen asks app_session to do. */
typedef enum {
    APP_UI_REQ_CAPTURE_LABEL = 0, /**< photo of the shipping label → POST /label */
    APP_UI_REQ_NEXT,              /**< POST /next */
    APP_UI_REQ_REPEAT,            /**< POST /repeat */
    APP_UI_REQ_INSPECT,           /**< 1–3 photos of the open box → POST /inspect */
    APP_UI_REQ_OVERRIDE,          /**< POST /override {"pin": app_ui_station_read_pin()} */
    APP_UI_REQ_ABORT,             /**< POST /abort */
} app_ui_request_t;

typedef void (*app_ui_request_cb_t)(app_ui_request_t request, void *ctx);

/** Register the request handler (NULL to detach); call before dispatch starts or on
 *  the UI loop. Without a handler the screen draws states but cannot act. */
esp_gsp_err_t app_ui_station_set_handler(app_ui_handle_t handle, app_ui_request_cb_t cb,
                                         void *ctx);

/** Push the latest backend state. Any task. Same version twice is ignored. */
esp_gsp_err_t app_ui_station_set_state(app_ui_handle_t handle,
                                       const app_ui_station_t *state);

/** The request could not be delivered (network, HTTP 409 busy/wrong_stage, bad photo).
 *  The screen leaves its "working" state and shows message briefly. Any task. */
esp_gsp_err_t app_ui_station_request_failed(app_ui_handle_t handle, app_ui_request_t request,
                                            const char *message);

/** PIN typed for the latest APP_UI_REQ_OVERRIDE (NUL-terminated, ≤ 8 digits). Any task. */
esp_gsp_err_t app_ui_station_read_pin(app_ui_handle_t handle, char out[9]);

/** Map a JSON alert code ("unknown_order", …) to the enum. NULL → NONE. */
app_ui_alert_t app_ui_alert_from_code(const char *code);
/** Map a JSON stage ("packing", …); unknown → SCAN_LABEL. */
app_ui_stage_t app_ui_stage_from_name(const char *name);

#ifdef __cplusplus
}
#endif
