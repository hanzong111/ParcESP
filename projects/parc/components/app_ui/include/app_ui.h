// SPDX-License-Identifier: Apache-2.0
#pragma once

/*
 * app_ui — FRONTEND part. Contract owned jointly; see docs/parc/interfaces.md.
 * Changing this header: update docs/parc/interfaces.md in the same commit and tell the team.
 */

#include <stdbool.h>
#include <stdint.h>
#include "esp_gsp.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Opaque UI controller; ownership and threading contracts: ../README.md. */
typedef struct app_ui *app_ui_handle_t;

/** What the user asked for. Delivered on the GSP render task; never block in the handler. */
typedef enum {
    APP_UI_ACTION_TALK_START = 0, /**< Legacy (voice-session demo); ignored by app_session. */
    APP_UI_ACTION_TALK_STOP,      /**< Legacy; ignored by app_session. */
    /* Packing flow (docs/parc/architecture.md#the-five-stages): */
    APP_UI_ACTION_SCAN_LABEL,     /**< Take a photo of the shipping label (stage 1 or 4). */
    APP_UI_ACTION_NEXT,           /**< Current item packed; go to the next (stage 2). */
    APP_UI_ACTION_REPEAT,         /**< Say the current item again (stage 2). */
    APP_UI_ACTION_INSPECT,        /**< Photograph the open box and inspect it (stage 3). */
    APP_UI_ACTION_ABORT,          /**< Drop the current parcel. */
} app_ui_action_t;

/** Packing stage shown on screen (mirrors the backend's stage). */
typedef enum {
    APP_UI_STAGE_SCAN_LABEL = 0,  /**< "Scan a shipping label" (also shows last result). */
    APP_UI_STAGE_PACKING,         /**< Current pick: item, variant, qty, progress. */
    APP_UI_STAGE_INSPECTION,      /**< Last inspection failed: show what is wrong. */
    APP_UI_STAGE_FINAL_SCAN,      /**< "Seal the box and scan the label". */
    APP_UI_STAGE_OFFLINE,         /**< Backend unreachable. */
} app_ui_stage_t;

typedef enum {
    APP_UI_VOICE_OFF = 0,
    APP_UI_VOICE_CONNECTING,
    APP_UI_VOICE_ON,
} app_ui_voice_t;

/** Everything the packing screen shows. Strings are borrowed for the call ("" = none);
 * app_ui_show() must copy what it keeps. */
typedef struct {
    app_ui_stage_t stage;
    bool busy;                    /**< Working (photo upload / inspection): show a spinner. */
    const char *order_id;         /**< Current parcel's order, e.g. "ORD-1001". */
    const char *packer;
    /* Stage 2: current pick. */
    const char *item_sku;         /**< For the product picture (GET /api/v1/products/{sku}/image). */
    const char *item_name;
    const char *item_variant;
    uint16_t item_qty;            /**< Units required for this line. */
    uint8_t item_index;           /**< 0-based; == item_total when all packed. */
    uint8_t item_total;
    bool packing_done;
    /* Stage 3 result. */
    bool has_inspection;
    bool inspection_passed;
    uint16_t units_verified;      /**< Units the inspection saw that match the order. */
    uint16_t units_required;
    const char *inspection_problem;   /**< e.g. "missing 1 Ceramic mug; unexpected red cup". */
    /* Alert banner: cancelled, duplicate, mismatch, wrong product, ... */
    const char *alert_code;
    const char *alert_message;
    /* Stage 5 result shown on the idle screen. */
    const char *last_order_id;    /**< "" when nothing recorded yet. */
    app_ui_voice_t voice;
} app_ui_view_t;

/** What the screen should show. Set by app_session from any task. */
typedef enum {
    APP_UI_STATUS_IDLE = 0,    /**< No session; ready to start. */
    APP_UI_STATUS_CONNECTING,  /**< Requesting a session / joining the channel. */
    APP_UI_STATUS_LISTENING,   /**< Connected; the agent is listening to the user. */
    APP_UI_STATUS_SPEAKING,    /**< Connected; the agent is speaking. */
    APP_UI_STATUS_ERROR,       /**< Last attempt failed; see app_ui_set_message(). */
} app_ui_status_t;

/** Called on the GSP render task. Must return quickly: post to a queue, do not block. */
typedef void (*app_ui_action_cb_t)(app_ui_action_t action, void *ctx);

/** Supervisor typed a PIN to pass a failed inspection. pin is digits only, borrowed. */
typedef void (*app_ui_override_cb_t)(const char *pin, void *ctx);

typedef struct {
    app_ui_action_cb_t on_action; /**< May be NULL (e.g. frontend-only simulator runs). */
    void *ctx;                    /**< Passed back to callbacks; must outlive the controller. */
    app_ui_override_cb_t on_override; /**< May be NULL. Render task; must not block. */
} app_ui_callbacks_t;

/** Value copy for diagnostics; no pointers into private controller state. */
typedef struct {
    uint32_t count;             /**< Template counter, kept until the real scene replaces it. */
    bool celebrating;           /**< Template animation active. */
    app_ui_status_t status;     /**< Last status passed to app_ui_set_status(). */
    esp_gsp_err_t last_error;   /**< Most recent callback/setter error, or ESP_GSP_OK. */
} app_ui_snapshot_t;

/** Create the controller for ui; the caller owns *out_handle.
 * callbacks may be NULL. ui must outlive the controller.
 * Returns ESP_GSP_OK or a GSP error; clears *out_handle on failure. */
esp_gsp_err_t app_ui_create(esp_gsp_handle_t ui, const app_ui_callbacks_t *callbacks,
                            app_ui_handle_t *out_handle);

/** Show a session status. Callable from ANY task (uses only thread-safe GSP setters). */
esp_gsp_err_t app_ui_set_status(app_ui_handle_t handle, app_ui_status_t status);

/** Show the packing screen. Callable from ANY task; strings in view are copied
 * (implementations use only thread-safe GSP setters). Called whenever the backend state
 * or voice state changes. */
esp_gsp_err_t app_ui_show(app_ui_handle_t handle, const app_ui_view_t *view);

/** Show a short UTF-8 line (subtitle, error hint). Copied before return; NULL clears.
 * Callable from ANY task. */
esp_gsp_err_t app_ui_set_message(app_ui_handle_t handle, const char *utf8);

/** Copy diagnostics; call on the UI loop or after dispatch stops. */
esp_gsp_err_t app_ui_read(app_ui_handle_t handle, app_ui_snapshot_t *out_snapshot);

/** Detach callbacks, release the controller and clear *handle.
 * Quiesce event/timer dispatch first and keep the borrowed ui alive. */
esp_gsp_err_t app_ui_destroy(app_ui_handle_t *handle);

#ifdef __cplusplus
}
#endif
