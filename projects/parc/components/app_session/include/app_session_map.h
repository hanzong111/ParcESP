// SPDX-License-Identifier: Apache-2.0
#pragma once

/*
 * Backend state -> screen state, the one conversion between app_backend and app_ui.
 * Pure C (no FreeRTOS, no I/O), so the GSP simulator's live mode uses the same code as
 * the device. Owned by the BACKEND part (app_session).
 */

#include "app_backend.h"
#include "app_ui_station.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Fill *out from *in (strings truncated to the screen's sizes). */
void app_session_map_state(const app_backend_state_t *in, app_ui_station_t *out);

#ifdef __cplusplus
}
#endif
