// SPDX-License-Identifier: Apache-2.0
#pragma once

/* Draws the screen model and the voice status onto the generated "parc" scene.
 * Render task only. Uses generated gsp_parc_* setters exclusively. */

#include "app_ui.h"
#include "app_ui_sim.h"
#include "buzz.h"
#include "station_model.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Redraw everything that depends on the station state and local screen state. */
esp_gsp_err_t sv_render(esp_gsp_handle_t ui, const sm_t *model);

/** Which Buzz copy to show and its mood for the current screen (decoration only). */
void sv_buzz_pick(const sm_t *model, buzz_instance_t *instance, buzz_mood_t *mood);

/** Voice chip in the header (app_ui_status_t contract). */
esp_gsp_err_t sv_render_voice(esp_gsp_handle_t ui, app_ui_status_t status);

/** Toast line; NULL or "" hides it. */
esp_gsp_err_t sv_render_toast(esp_gsp_handle_t ui, const char *utf8);

/** Simulator sheet: pill visibility, sheet visibility and highlighted choices. */
esp_gsp_err_t sv_render_sim(esp_gsp_handle_t ui, bool attached, bool sheet_open,
                            const app_ui_sim_choices_t *choices);

#ifdef __cplusplus
}
#endif
