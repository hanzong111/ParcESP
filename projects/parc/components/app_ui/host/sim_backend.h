// SPDX-License-Identifier: Apache-2.0
#pragma once

/*
 * SIMULATOR ONLY: an in-process stand-in for one backend station, following the rules
 * of backend/app/workflow.py and the orders in backend/seed/demo.json. Never linked
 * into firmware. Each action returns NULL on success or a 409-style error message.
 */

#include "app_ui_sim.h"
#include "app_ui_station.h"

#define SIM_SUPERVISOR_PIN "0000"   /* backend default supervisor_pin */

void sim_backend_init(void);
void sim_backend_state(app_ui_station_t *out);

const char *sim_backend_label(app_ui_sim_label_t stage1, app_ui_sim_seal_t stage4);
const char *sim_backend_next(void);
const char *sim_backend_repeat(void);
/** Starts an inspection (busy = true); finish it with sim_backend_inspect_done(). */
const char *sim_backend_inspect_start(void);
void sim_backend_inspect_done(app_ui_sim_qa_t result, bool vision_error);
const char *sim_backend_override(const char *pin);
const char *sim_backend_abort(void);
