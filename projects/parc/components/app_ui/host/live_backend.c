// SPDX-License-Identifier: Apache-2.0
/* SIMULATOR ONLY: live mode, see live_backend.h. */
#include "live_backend.h"

#include <curl/curl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "app_session_map.h"
#include "blank_jpeg.h"
#include "cJSON.h"
#include "state_json.h"

#define POLL_MS        1000
#define QUEUE_MAX      8
#define REPLY_MAX      (64 * 1024)
#define URL_MAX        256
#define PIN_MAX        9
#define ORDER_ID_MAX   32
#define CANCELLED_DEMO_ORDER "ORD-1003"   /* backend/seed/demo.json */
#define UNKNOWN_DEMO_ORDER   "ORD-9999"
#define DEMO_LABEL           "ORD-2000"           /* backend/app/demo_orders.py */

typedef enum { JOB_REQUEST, JOB_VOICE } job_kind_t;

typedef struct {
    job_kind_t kind;
    app_ui_request_t request;
    app_ui_sim_choices_t choices;
    char pin[PIN_MAX];
    bool voice_on;
} job_t;

typedef struct {
    char *data;
    size_t len;
} buffer_t;

/* One multipart photo field. */
typedef struct {
    const char *field;
    const char *filename;
    const void *data;
    size_t len;
} photo_t;

/* Single adapter instance (the bridge ABI has no context). Fields below the mutex are
 * shared between the render task (enqueue) and the worker thread. */
static struct {
    app_ui_handle_t ui;
    char base_url[URL_MAX];
    char station[33];
    pthread_t thread;
    bool running;

    pthread_mutex_t lock;
    pthread_cond_t wake;
    job_t queue[QUEUE_MAX];
    unsigned count;
    bool stop;

    /* worker thread only */
    app_backend_state_t state;
    app_ui_station_t screen;
    uint32_t shown_version;
    bool shown_any;          /* version 0 is a real state: compare only after a push */
    bool have_state;
    uint32_t capture_served; /* last voice photo request taken (state.capture_seq) */
} live = {.lock = PTHREAD_MUTEX_INITIALIZER, .wake = PTHREAD_COND_INITIALIZER};

/* ---------------- HTTP ---------------- */

static size_t on_body(char *ptr, size_t size, size_t n, void *ctx)
{
    buffer_t *b = ctx;
    size_t len = size * n;
    if (b->len + len >= REPLY_MAX) {
        return 0;   /* abort: reply too large */
    }
    char *grown = realloc(b->data, b->len + len + 1);
    if (!grown) {
        return 0;
    }
    b->data = grown;
    memcpy(b->data + b->len, ptr, len);
    b->len += len;
    b->data[b->len] = '\0';
    return len;
}

/* Returns the HTTP status, or -1 on a network error. Caller frees reply->data. */
static long http(const char *method, const char *path, const photo_t *photo, const char *json,
                 long timeout_s, buffer_t *reply)
{
    char url[URL_MAX * 2];
    snprintf(url, sizeof(url), "%s%s", live.base_url, path);
    CURL *curl = curl_easy_init();
    if (!curl) {
        return -1;
    }
    struct curl_slist *headers = NULL;
    curl_mime *mime = NULL;
    curl_easy_setopt(curl, CURLOPT_URL, url);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, timeout_s);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, on_body);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, reply);
    curl_easy_setopt(curl, CURLOPT_NOPROXY, "*");
    if (photo) {
        mime = curl_mime_init(curl);   /* bound to this handle */
        curl_mimepart *part = curl_mime_addpart(mime);
        curl_mime_name(part, photo->field);
        curl_mime_filename(part, photo->filename);
        curl_mime_type(part, "image/jpeg");
        curl_mime_data(part, photo->data, photo->len);
        curl_easy_setopt(curl, CURLOPT_MIMEPOST, mime);
    } else if (json) {
        headers = curl_slist_append(headers, "Content-Type: application/json");
        curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
        curl_easy_setopt(curl, CURLOPT_POSTFIELDS, json);
    } else if (strcmp(method, "POST") == 0) {
        curl_easy_setopt(curl, CURLOPT_POSTFIELDS, "");
    }
    long status = -1;
    if (curl_easy_perform(curl) == CURLE_OK) {
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
    }
    curl_slist_free_all(headers);
    curl_easy_cleanup(curl);
    curl_mime_free(mime);
    return status;
}

static void station_path(char *out, size_t size, const char *suffix)
{
    snprintf(out, size, "/api/v1/stations/%s%s", live.station, suffix);
}

/* ---------------- screen ---------------- */

static void push_state(void)
{
    if (!live.have_state || (live.shown_any && live.state.version == live.shown_version)) {
        return;
    }
    app_session_map_state(&live.state, &live.screen);
    const esp_gsp_err_t err = app_ui_station_set_state(live.ui, &live.screen);
    fprintf(stderr, "live: state v%u stage=%d order=%s alert=%d -> screen %s\n",
            (unsigned)live.screen.version, (int)live.screen.stage,
            live.screen.has_order ? live.screen.order_id : "-", (int)live.screen.alert,
            err == ESP_GSP_OK ? "ok" : "REJECTED");
    if (err == ESP_GSP_OK) {
        live.shown_version = live.state.version;
        live.shown_any = true;
    }
}

/* Parse a state reply; on HTTP/network errors tell the screen (like app_session). */
static void finish(app_ui_request_t request, bool is_request, long status, buffer_t *reply)
{
    if (status == 200 && reply->data &&
            state_json_parse(reply->data, reply->len, &live.state) == ESP_OK) {
        live.have_state = true;
        push_state();
        return;
    }
    if (!is_request) {
        return;
    }
    const char *message = status < 0 ? "Network error: packing server unreachable"
                          : status == 409 ? "Not possible right now"
                          : status == 413 || status == 400 ? "Photo rejected, try again"
                          : "Packing server error";
    fprintf(stderr, "live: request %d failed (HTTP %ld)\n", (int)request, status);
    app_ui_station_request_failed(live.ui, request, message);
}

static void poll_state(void)
{
    char path[96];
    station_path(path, sizeof(path), "/state");
    buffer_t reply = {0};
    long status = http("GET", path, NULL, NULL, 5, &reply);
    finish(0, false, status, &reply);
    free(reply.data);
}

/* ---------------- simulated camera ---------------- */

/* Pick an order from GET /api/v1/web/orders with `status`, skipping `skip`: the newest
 * (highest ID) one, so an order you just created is the one the "camera" sees. */
static bool find_order(const char *status, const char *skip, char out[ORDER_ID_MAX])
{
    buffer_t reply = {0};
    bool found = false;
    if (http("GET", "/api/v1/web/orders", NULL, NULL, 5, &reply) == 200 && reply.data) {
        cJSON *root = cJSON_ParseWithLength(reply.data, reply.len);
        const cJSON *order;
        cJSON_ArrayForEach(order, root) {
            const cJSON *id = cJSON_GetObjectItemCaseSensitive(order, "id");
            const cJSON *st = cJSON_GetObjectItemCaseSensitive(order, "status");
            if (cJSON_IsString(id) && cJSON_IsString(st) && strcmp(st->valuestring, status) == 0 &&
                    (!skip || strcmp(id->valuestring, skip) != 0)) {
                snprintf(out, ORDER_ID_MAX, "%s", id->valuestring);   /* keep the last match */
                found = true;
            }
        }
        cJSON_Delete(root);
    }
    free(reply.data);
    return found;
}

/* Which label the "camera" sees, from the SIM sheet and the current stage. NULL = blank. */
static const char *label_for(const app_ui_sim_choices_t *c, char buf[ORDER_ID_MAX])
{
    const char *current = live.state.order_id;
    if (live.state.stage == APP_BACKEND_STAGE_FINAL_SCAN) {
        switch (c->seal) {
        case APP_UI_SIM_SEAL_MISMATCH:
            return find_order("open", current, buf) ? buf : UNKNOWN_DEMO_ORDER;
        case APP_UI_SIM_SEAL_CANCELLED:
            return CANCELLED_DEMO_ORDER;
        default:
            snprintf(buf, ORDER_ID_MAX, "%s", current);
            return buf;
        }
    }
    switch (c->label) {
    case APP_UI_SIM_LABEL_UNREADABLE:
        return NULL;
    case APP_UI_SIM_LABEL_UNKNOWN:
        return UNKNOWN_DEMO_ORDER;
    case APP_UI_SIM_LABEL_CANCELLED:
        return CANCELLED_DEMO_ORDER;
    case APP_UI_SIM_LABEL_DUPLICATE:
        return find_order("packed", NULL, buf) ? buf : CANCELLED_DEMO_ORDER;
    default:
        /* Newest open order; with none open, the demo label (the backend starts the next
         * ORD-20xx for it, see backend/app/demo_orders.py). */
        return find_order("open", NULL, buf) ? buf : DEMO_LABEL;
    }
}

static void post_photo(app_ui_request_t request, const char *suffix, const char *field,
                       const void *data, size_t len, const char *filename, long timeout_s)
{
    char path[96];
    station_path(path, sizeof(path), suffix);
    const photo_t photo = {field, filename, data, len};
    buffer_t reply = {0};
    long status = http("POST", path, &photo, NULL, timeout_s, &reply);
    finish(request, true, status, &reply);
    free(reply.data);
}

static void capture_label(const app_ui_sim_choices_t *choices)
{
    char buf[ORDER_ID_MAX];
    const char *order = label_for(choices, buf);
    if (!order) {
        post_photo(APP_UI_REQ_CAPTURE_LABEL, "/label", "photo", blank_jpeg, sizeof(blank_jpeg),
                   "blank.jpg", 30);
        return;
    }
    char path[96];
    snprintf(path, sizeof(path), "/api/v1/orders/%s/label.png", order);
    buffer_t png = {0};
    long status = http("GET", path, NULL, NULL, 5, &png);
    if (status != 200 || !png.data) {
        app_ui_station_request_failed(live.ui, APP_UI_REQ_CAPTURE_LABEL,
                                      "Network error: packing server unreachable");
    } else {
        fprintf(stderr, "live: camera sees label %s\n", order);
        post_photo(APP_UI_REQ_CAPTURE_LABEL, "/label", "photo", png.data, png.len, "label.png", 30);
    }
    free(png.data);
}

static void inspect(void)
{
    const char *path = getenv("PARC_SIM_BOX_PHOTO");
    if (path && *path) {
        FILE *f = fopen(path, "rb");
        if (f) {
            fseek(f, 0, SEEK_END);
            long size = ftell(f);
            rewind(f);
            char *data = size > 0 ? malloc((size_t)size) : NULL;
            if (data && fread(data, 1, (size_t)size, f) == (size_t)size) {
                fclose(f);
                post_photo(APP_UI_REQ_INSPECT, "/inspect", "photos", data, (size_t)size, "box.jpg", 90);
                free(data);
                return;
            }
            free(data);
            fclose(f);
        }
        fprintf(stderr, "live: cannot read PARC_SIM_BOX_PHOTO=%s, using a grey photo\n", path);
    }
    post_photo(APP_UI_REQ_INSPECT, "/inspect", "photos", blank_jpeg, sizeof(blank_jpeg), "box.jpg", 90);
}

/* ---------------- worker ---------------- */

/* The voice agent asked for a photo: take it like the matching screen tap, once per seq.
 * Label photos use the SIM sheet's default (a valid label). */
static void serve_voice_capture(void)
{
    if (!live.have_state || live.state.capture == APP_BACKEND_CAPTURE_NONE ||
            live.state.capture_seq == live.capture_served) {
        return;
    }
    live.capture_served = live.state.capture_seq;
    fprintf(stderr, "live: voice asked for a %s photo\n",
            live.state.capture == APP_BACKEND_CAPTURE_PARCEL ? "box" : "label");
    if (live.state.capture == APP_BACKEND_CAPTURE_PARCEL) {
        inspect();
    } else {
        const app_ui_sim_choices_t defaults = {0};
        capture_label(&defaults);
    }
}

static void run(const job_t *job)
{
    if (job->kind == JOB_VOICE) {
        if (!job->voice_on) {
            app_ui_set_status(live.ui, APP_UI_STATUS_IDLE);
            app_ui_set_message(live.ui, NULL);
            return;
        }
        char path[96];
        station_path(path, sizeof(path), "/voice");
        buffer_t reply = {0};
        long status = http("GET", path, NULL, NULL, 20, &reply);
        free(reply.data);
        app_ui_set_status(live.ui, status == 200 ? APP_UI_STATUS_LISTENING : APP_UI_STATUS_ERROR);
        app_ui_set_message(live.ui, status == 200 ? "Voice agent ready: audio in the voice page"
                                                  : "Voice unavailable");
        if (status == 200) {
            fprintf(stderr, "live: hear the agent at %s/voice-test?station=%s\n",
                    live.base_url, live.station);
        }
        return;
    }
    char path[96];
    buffer_t reply = {0};
    long status;
    switch (job->request) {
    case APP_UI_REQ_CAPTURE_LABEL:
        capture_label(&job->choices);
        return;
    case APP_UI_REQ_INSPECT:
        inspect();
        return;
    case APP_UI_REQ_OVERRIDE: {
        char body[48];
        snprintf(body, sizeof(body), "{\"pin\":\"%s\"}", job->pin);
        station_path(path, sizeof(path), "/override");
        status = http("POST", path, NULL, body, 5, &reply);
        break;
    }
    case APP_UI_REQ_NEXT:
        station_path(path, sizeof(path), "/next");
        status = http("POST", path, NULL, NULL, 5, &reply);
        break;
    case APP_UI_REQ_REPEAT:
        station_path(path, sizeof(path), "/repeat");
        status = http("POST", path, NULL, NULL, 5, &reply);
        break;
    case APP_UI_REQ_ABORT:
        station_path(path, sizeof(path), "/abort");
        status = http("POST", path, NULL, NULL, 5, &reply);
        break;
    default:
        return;
    }
    finish(job->request, true, status, &reply);
    free(reply.data);
}

static void *worker(void *arg)
{
    (void)arg;
    for (;;) {
        pthread_mutex_lock(&live.lock);
        if (live.count == 0 && !live.stop) {
            struct timespec until;
            clock_gettime(CLOCK_REALTIME, &until);
            until.tv_sec += POLL_MS / 1000;
            pthread_cond_timedwait(&live.wake, &live.lock, &until);
        }
        if (live.stop) {
            pthread_mutex_unlock(&live.lock);
            return NULL;
        }
        job_t job;
        bool have_job = live.count > 0;
        if (have_job) {
            job = live.queue[0];
            memmove(live.queue, live.queue + 1, --live.count * sizeof(job_t));
        }
        pthread_mutex_unlock(&live.lock);

        if (have_job) {
            run(&job);
            memset(job.pin, 0, sizeof(job.pin));
        }
        poll_state();
        serve_voice_capture();
    }
}

static void enqueue(const job_t *job)
{
    pthread_mutex_lock(&live.lock);
    if (live.count < QUEUE_MAX) {
        live.queue[live.count++] = *job;
        pthread_cond_signal(&live.wake);
    } else {
        fprintf(stderr, "live: queue full, dropping request\n");
    }
    pthread_mutex_unlock(&live.lock);
}

/* ---------------- public ---------------- */

bool live_backend_start(app_ui_handle_t ui, const char *base_url, const char *station_id)
{
    if (live.running || !base_url || !*base_url) {
        return false;
    }
    curl_global_init(CURL_GLOBAL_DEFAULT);
    live.ui = ui;
    snprintf(live.base_url, sizeof(live.base_url), "%s", base_url);
    size_t n = strlen(live.base_url);
    if (n && live.base_url[n - 1] == '/') {
        live.base_url[n - 1] = '\0';
    }
    snprintf(live.station, sizeof(live.station), "%s",
             station_id && *station_id ? station_id : "sim1");
    live.stop = false;
    if (pthread_create(&live.thread, NULL, worker, NULL) != 0) {
        return false;
    }
    live.running = true;
    fprintf(stderr, "live: screen wired to %s, station %s\n", live.base_url, live.station);
    return true;
}

void live_backend_request(app_ui_request_t request, const app_ui_sim_choices_t *choices,
                          const char *pin)
{
    job_t job = {.kind = JOB_REQUEST, .request = request};
    if (choices) {
        job.choices = *choices;
    }
    if (pin) {
        snprintf(job.pin, sizeof(job.pin), "%s", pin);
    }
    enqueue(&job);
}

void live_backend_voice(bool on)
{
    const job_t job = {.kind = JOB_VOICE, .voice_on = on};
    enqueue(&job);
}

void live_backend_stop(void)
{
    if (!live.running) {
        return;
    }
    pthread_mutex_lock(&live.lock);
    live.stop = true;
    pthread_cond_signal(&live.wake);
    pthread_mutex_unlock(&live.lock);
    pthread_join(live.thread, NULL);
    live.running = false;
    curl_global_cleanup();
}
