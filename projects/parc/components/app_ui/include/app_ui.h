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
    APP_UI_ACTION_TALK_START = 0, /**< User wants to start a voice session. */
    APP_UI_ACTION_TALK_STOP,      /**< User wants to end the current voice session. */
} app_ui_action_t;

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

typedef struct {
    app_ui_action_cb_t on_action; /**< May be NULL (e.g. frontend-only simulator runs). */
    void *ctx;                    /**< Passed back to on_action; must outlive the controller. */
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
