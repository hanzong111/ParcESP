// SPDX-License-Identifier: Apache-2.0
#pragma once

/*
 * SIMULATOR ONLY: "live mode" — the screen talks to the REAL backend/ over HTTP instead of
 * the in-process fake (sim_backend.c). Enabled when PARC_BACKEND_URL is set, e.g.
 *     PARC_BACKEND_URL=http://127.0.0.1:8000 python mosaico.py project sim ...
 * Uses the device's own parser (app_backend/state_json.c) and mapper
 * (app_session/app_session_map.c), so the simulator shows exactly what the device would.
 *
 * There is no camera on the PC: label photos are QR labels fetched from the backend
 * (chosen with the SIM sheet), inspection photos come from PARC_SIM_BOX_PHOTO (a JPEG
 * path) or a plain grey picture.
 */

#include <stdbool.h>

#include "app_ui_sim.h"
#include "app_ui_station.h"

/** Start the HTTP worker thread. Returns false if live mode is unavailable. */
bool live_backend_start(app_ui_handle_t ui, const char *base_url, const char *station_id);

/** Queue a screen request (render task; never blocks). pin is used for OVERRIDE. */
void live_backend_request(app_ui_request_t request, const app_ui_sim_choices_t *choices,
                          const char *pin);

/** Voice chip: on/off (no audio in the simulator; checks GET /voice). */
void live_backend_voice(bool on);

/** Stop the worker thread. */
void live_backend_stop(void);
