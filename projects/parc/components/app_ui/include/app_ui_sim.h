// SPDX-License-Identifier: Apache-2.0
#pragma once

/*
 * SIMULATOR ONLY. Shows the amber "SIM" pill and the simulator-controls sheet so the
 * host adapter (host/platform_pc.c, a fake backend station) can pick outcomes.
 * The device firmware never calls app_ui_sim_attach(), so the pill and sheet stay
 * hidden and their buttons do nothing.
 */

#include "app_ui.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    APP_UI_SIM_LABEL_VALID = 0, APP_UI_SIM_LABEL_UNREADABLE, APP_UI_SIM_LABEL_UNKNOWN,
    APP_UI_SIM_LABEL_CANCELLED, APP_UI_SIM_LABEL_DUPLICATE,
} app_ui_sim_label_t;

typedef enum {
    APP_UI_SIM_QA_PASS = 0, APP_UI_SIM_QA_MISSING, APP_UI_SIM_QA_WRONG,
    APP_UI_SIM_QA_EXTRA, APP_UI_SIM_QA_UNSURE,
} app_ui_sim_qa_t;

typedef enum {
    APP_UI_SIM_SEAL_MATCH = 0, APP_UI_SIM_SEAL_MISMATCH, APP_UI_SIM_SEAL_CANCELLED,
} app_ui_sim_seal_t;

typedef enum {
    APP_UI_SIM_FAIL_NONE = 0, APP_UI_SIM_FAIL_VISION, APP_UI_SIM_FAIL_NETWORK,
} app_ui_sim_fail_t;

/** Choices made on the simulator sheet. */
typedef struct {
    app_ui_sim_label_t label;
    app_ui_sim_qa_t qa;
    app_ui_sim_seal_t seal;
    app_ui_sim_fail_t fail;
} app_ui_sim_choices_t;

typedef enum {
    APP_UI_SIM_EVENT_CHOICES_CHANGED = 0, /**< Read new values with app_ui_sim_read(). */
} app_ui_sim_event_t;

typedef void (*app_ui_sim_cb_t)(app_ui_sim_event_t event, void *ctx);

/** Reveal the SIM pill and route sheet buttons to cb (render task). */
esp_gsp_err_t app_ui_sim_attach(app_ui_handle_t handle, app_ui_sim_cb_t cb, void *ctx);
/** Copy the current choices (render task / UI loop). */
esp_gsp_err_t app_ui_sim_read(app_ui_handle_t handle, app_ui_sim_choices_t *out);
/** Reset one-shot choices (render task), e.g. QA back to PASS after it was used. */
esp_gsp_err_t app_ui_sim_set(app_ui_handle_t handle, const app_ui_sim_choices_t *choices);

#ifdef __cplusplus
}
#endif
