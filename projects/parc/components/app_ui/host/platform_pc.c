// SPDX-License-Identifier: Apache-2.0
/*
 * SIMULATOR ONLY: plays app_session for the screen. Requests go to an in-process fake
 * backend station (sim_backend.c, same rules as backend/app/workflow.py) after
 * realistic delays, and every change is pushed back with app_ui_station_set_state(),
 * exactly as app_session will do after its HTTP calls. Outcomes are picked on the
 * amber SIM sheet. The device build never compiles this directory.
 *
 * LIVE MODE: with PARC_BACKEND_URL set (e.g. http://127.0.0.1:8000) requests go to the
 * real backend/ over HTTP instead (live_backend.c); PARC_STATION_ID picks the station
 * (default "sim1"). The SIM sheet then only chooses which label the "camera" sees.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "app_ui.h"
#include "app_ui_sim.h"
#include "app_ui_station.h"
#include "gsp_sim_bridge.h"
#include "sim_backend.h"
#ifdef PARC_SIM_LIVE
#include "live_backend.h"
#endif

#define TICK_MS 100
#define MAX_PENDING 6

typedef enum {
    DO_PUBLISH,          /* push the current state (first connection) */
    DO_LABEL,
    DO_NEXT,
    DO_REPEAT,
    DO_INSPECT_START,
    DO_INSPECT_DONE,
    DO_OVERRIDE,
    DO_ABORT,
    DO_NETWORK_FAIL,
    DO_VOICE,
} job_kind_t;

typedef struct {
    job_kind_t kind;
    uint32_t due_ms;
    app_ui_request_t request;
    app_ui_sim_choices_t choices; /* captured when the request was made */
    char pin[9];
} job_t;

/* The bridge ABI has no caller context; this is the single adapter instance. */
static struct {
    app_ui_handle_t controller;
    void *timer;
    uint32_t now_ms;
    job_t jobs[MAX_PENDING];
    unsigned job_count;
    bool live;           /* requests go to the real backend (live_backend.c) */
} sim;

static void schedule(const job_t *job, uint32_t delay_ms)
{
    if (sim.job_count == MAX_PENDING) {
        fprintf(stderr, "sim: job queue full, dropping %d\n", (int)job->kind);
        return;
    }
    sim.jobs[sim.job_count] = *job;
    sim.jobs[sim.job_count].due_ms = sim.now_ms + delay_ms;
    sim.job_count++;
}

static void publish(void)
{
    app_ui_station_t state;
    sim_backend_state(&state);
    app_ui_station_set_state(sim.controller, &state);
}

/* Like app_session: a 409 or network error goes back as request_failed. */
static void finish(app_ui_request_t request, const char *error)
{
    if (error) {
        app_ui_station_request_failed(sim.controller, request, error);
    }
    publish();
}

static void run(const job_t *job)
{
    switch (job->kind) {
    case DO_PUBLISH:
        publish();
        break;
    case DO_LABEL:
        finish(job->request, sim_backend_label(job->choices.label, job->choices.seal));
        break;
    case DO_NEXT:
        finish(job->request, sim_backend_next());
        break;
    case DO_REPEAT:
        finish(job->request, sim_backend_repeat());
        break;
    case DO_INSPECT_START: {
        const char *err = sim_backend_inspect_start();
        finish(job->request, err);
        if (!err) {
            job_t done = *job;
            done.kind = DO_INSPECT_DONE;
            schedule(&done, 2400);
        }
        break;
    }
    case DO_INSPECT_DONE:
        sim_backend_inspect_done(job->choices.qa, job->choices.fail == APP_UI_SIM_FAIL_VISION);
        publish();
        break;
    case DO_OVERRIDE:
        finish(job->request, sim_backend_override(job->pin));
        break;
    case DO_ABORT:
        finish(job->request, sim_backend_abort());
        break;
    case DO_NETWORK_FAIL:
        app_ui_station_request_failed(sim.controller, job->request,
                                      "Network error: packing server unreachable");
        break;
    case DO_VOICE:
        app_ui_set_status(sim.controller, APP_UI_STATUS_LISTENING);
        app_ui_set_message(sim.controller, NULL);
        break;
    }
}

static void tick(esp_gsp_handle_t ui, void *ctx)
{
    (void)ui;
    (void)ctx;
    sim.now_ms += TICK_MS;
    for (unsigned i = 0; i < sim.job_count;) {
        if ((int32_t)(sim.now_ms - sim.jobs[i].due_ms) >= 0) {
            const job_t job = sim.jobs[i];
            sim.jobs[i] = sim.jobs[--sim.job_count];
            run(&job);
        } else {
            ++i;
        }
    }
}

/* ------------------------------------------------------------------ */
/* requests from the screen (what app_session does with HTTP)         */
/* ------------------------------------------------------------------ */

static void on_request(app_ui_request_t request, void *ctx)
{
    (void)ctx;
    job_t job = {.request = request};
    app_ui_sim_read(sim.controller, &job.choices);
#ifdef PARC_SIM_LIVE
    if (sim.live) {
        if (request == APP_UI_REQ_OVERRIDE) {
            app_ui_station_read_pin(sim.controller, job.pin);
        }
        live_backend_request(request, &job.choices, job.pin);
        memset(job.pin, 0, sizeof(job.pin));
        app_ui_sim_choices_t reset = job.choices;   /* one-shot choices, as below */
        reset.label = APP_UI_SIM_LABEL_VALID;
        reset.seal = APP_UI_SIM_SEAL_MATCH;
        app_ui_sim_set(sim.controller, &reset);
        return;
    }
#endif

    /* One-shot choices go back to the happy path once used. */
    app_ui_sim_choices_t reset = job.choices;
    if (job.choices.fail == APP_UI_SIM_FAIL_NETWORK) {
        job.kind = DO_NETWORK_FAIL;
        reset.fail = APP_UI_SIM_FAIL_NONE;
        app_ui_sim_set(sim.controller, &reset);
        schedule(&job, 900);
        return;
    }
    switch (request) {
    case APP_UI_REQ_CAPTURE_LABEL:
        job.kind = DO_LABEL;
        reset.label = APP_UI_SIM_LABEL_VALID;
        reset.seal = APP_UI_SIM_SEAL_MATCH;
        schedule(&job, 1300);
        break;
    case APP_UI_REQ_NEXT:
        job.kind = DO_NEXT;
        schedule(&job, 150);
        break;
    case APP_UI_REQ_REPEAT:
        job.kind = DO_REPEAT;
        schedule(&job, 150);
        break;
    case APP_UI_REQ_INSPECT:
        job.kind = DO_INSPECT_START;
        reset.qa = APP_UI_SIM_QA_PASS;
        if (reset.fail == APP_UI_SIM_FAIL_VISION) {
            reset.fail = APP_UI_SIM_FAIL_NONE;
        }
        schedule(&job, 700);
        break;
    case APP_UI_REQ_OVERRIDE:
        job.kind = DO_OVERRIDE;
        app_ui_station_read_pin(sim.controller, job.pin);
        schedule(&job, 600);
        break;
    case APP_UI_REQ_ABORT:
        job.kind = DO_ABORT;
        schedule(&job, 400);
        break;
    }
    app_ui_sim_set(sim.controller, &reset);
}

/* Voice chip: the TALK_START/STOP contract, answered like app_session would. */
static void fake_session(app_ui_action_t action, void *ctx)
{
    (void)ctx;
#ifdef PARC_SIM_LIVE
    if (sim.live) {
        live_backend_voice(action == APP_UI_ACTION_TALK_START);
        if (action == APP_UI_ACTION_TALK_START) {
            app_ui_set_status(sim.controller, APP_UI_STATUS_CONNECTING);
        }
        return;
    }
#endif
    if (action == APP_UI_ACTION_TALK_START) {
        fprintf(stderr, "ui_backend: TALK_START -> CONNECTING -> LISTENING (simulated)\n");
        app_ui_set_status(sim.controller, APP_UI_STATUS_CONNECTING);
        app_ui_set_message(sim.controller, "Connecting voice assistant (simulated)…");
        const job_t job = {.kind = DO_VOICE};
        schedule(&job, 1000);
    } else {
        fprintf(stderr, "ui_backend: TALK_STOP -> IDLE (simulated)\n");
        app_ui_set_status(sim.controller, APP_UI_STATUS_IDLE);
        app_ui_set_message(sim.controller, NULL);
    }
}

esp_gsp_err_t gsp_bridge_app_init(esp_gsp_handle_t ui)
{
    const app_ui_callbacks_t callbacks = {.on_action = fake_session, .ctx = NULL};
    esp_gsp_err_t err = app_ui_create(ui, &callbacks, &sim.controller);
    if (err != ESP_GSP_OK) {
        return err;
    }
    app_ui_station_set_handler(sim.controller, on_request, NULL);
    err = app_ui_sim_attach(sim.controller, NULL, NULL);
    if (err != ESP_GSP_OK) {
        return err;
    }
#ifdef PARC_SIM_LIVE
    const char *url = getenv("PARC_BACKEND_URL");
    if (url && *url) {
        sim.live = live_backend_start(sim.controller, url, getenv("PARC_STATION_ID"));
        if (sim.live) {
            return ESP_GSP_OK;   /* the live worker pushes states; no fake timer jobs */
        }
        fprintf(stderr, "sim: live mode failed to start, using the fake backend\n");
    }
#endif
    sim_backend_init();
    sim.timer = esp_gsp_timer_create(ui, TICK_MS, tick, NULL);
    if (!sim.timer) {
        return ESP_GSP_ERR_NO_MEM;
    }
    const job_t first = {.kind = DO_PUBLISH};
    schedule(&first, 600); /* "Connecting" briefly, like the first poll */
    return ESP_GSP_OK;
}

void gsp_bridge_app_deinit(esp_gsp_handle_t ui)
{
#ifdef PARC_SIM_LIVE
    live_backend_stop();
#endif
    if (sim.timer) {
        esp_gsp_timer_delete(ui, sim.timer);
        sim.timer = NULL;
    }
    app_ui_snapshot_t snapshot;
    if (app_ui_read(sim.controller, &snapshot) == ESP_GSP_OK) {
        fprintf(stderr, "ui_backend: orders_done=%u, status=%d, last_error=%d\n",
                (unsigned)snapshot.count, (int)snapshot.status, (int)snapshot.last_error);
    }
    /* The bridge calls deinit after poll exits; no callbacks can use the state. */
    const esp_gsp_err_t err = app_ui_destroy(&sim.controller);
    if (err != ESP_GSP_OK) {
        fprintf(stderr, "ui_backend: cleanup failed (%d)\n", err);
    }
}
