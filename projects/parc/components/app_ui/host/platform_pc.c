// SPDX-License-Identifier: Apache-2.0
#include <stdio.h>
#include "app_ui.h"
#include "gsp_sim_bridge.h"

/* Simulator-only stand-in for app_session: the frontend can exercise every
 * status without a backend, Agora or a board. The device build never compiles this. */

/* The bridge ABI has no caller context. Keep only its owned opaque handle here. */
static struct {
    app_ui_handle_t controller;
} backend;

static void fake_session(app_ui_action_t action, void *ctx)
{
    (void)ctx;
    if (action == APP_UI_ACTION_TALK_START) {
        fprintf(stderr, "ui_backend: TALK_START -> LISTENING (simulated)\n");
        app_ui_set_status(backend.controller, APP_UI_STATUS_LISTENING);
        app_ui_set_message(backend.controller, "Simulated session: listening");
    } else {
        fprintf(stderr, "ui_backend: TALK_STOP -> IDLE (simulated)\n");
        app_ui_set_status(backend.controller, APP_UI_STATUS_IDLE);
        app_ui_set_message(backend.controller, NULL);
    }
}

esp_gsp_err_t gsp_bridge_app_init(esp_gsp_handle_t ui)
{
    const app_ui_callbacks_t callbacks = {.on_action = fake_session, .ctx = NULL};
    return app_ui_create(ui, &callbacks, &backend.controller);
}

void gsp_bridge_app_deinit(esp_gsp_handle_t ui)
{
    (void)ui;
    app_ui_snapshot_t snapshot;
    if (app_ui_read(backend.controller, &snapshot) == ESP_GSP_OK) {
        fprintf(stderr, "ui_backend: count=%u, status=%d, last_error=%d\n",
                (unsigned)snapshot.count, (int)snapshot.status, (int)snapshot.last_error);
    }
    /* The bridge calls deinit after poll exits; no callbacks can use the state. */
    const esp_gsp_err_t err = app_ui_destroy(&backend.controller);
    if (err != ESP_GSP_OK) {
        fprintf(stderr, "ui_backend: cleanup failed (%d)\n", err);
    }
}
