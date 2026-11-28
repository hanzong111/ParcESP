// SPDX-License-Identifier: Apache-2.0
/* HTTP client for backend/ (docs/parc/interfaces.md#http-api-backend).
 * One request at a time from the owning task; each call opens its own connection. */
#include "app_backend.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "state_json.h"

static const char *TAG = "app_backend";

#define RESPONSE_MAX        8192   /* Largest JSON reply we accept. */
#define URL_MAX             (APP_BACKEND_URL_MAX + APP_BACKEND_STATION_ID_MAX + 48)
#define TIMEOUT_SHORT_MS    10000  /* internet round trips (tunnel) */
#define TIMEOUT_LABEL_MS    30000
#define TIMEOUT_INSPECT_MS  90000
#define TIMEOUT_VOICE_MS    20000
#define PIN_MAX             12
#define MULTIPART_BOUNDARY  "----parcesp7d1f3b"
#define PART_HEADER_MAX     160
#define MAX_PARTS           (APP_BACKEND_MAX_PHOTOS * 2 + 1)

struct app_backend {
    app_backend_config_t config;
    char *response;            /* RESPONSE_MAX bytes, owned; reused by every call. */
    esp_http_client_handle_t client;   /* persistent connection, NULL until first use */
};

typedef struct {
    const void *data;
    size_t len;
} body_part_t;

static bool valid_station_id(const char *id)
{
    size_t n = strlen(id);
    if (n == 0 || n > 32) {
        return false;
    }
    for (size_t i = 0; i < n; ++i) {
        if (!isalnum((unsigned char)id[i]) && id[i] != '_' && id[i] != '-') {
            return false;
        }
    }
    return true;
}

static esp_err_t map_status(int status)
{
    switch (status) {
    case 200:
    case 201:
        return ESP_OK;
    case 409:
        return ESP_ERR_INVALID_STATE;
    case 400:
    case 413:
        return ESP_ERR_INVALID_SIZE;
    case 422:
        return ESP_ERR_INVALID_ARG;
    default:
        return ESP_FAIL;
    }
}

/* One persistent connection (HTTP keep-alive): over an HTTPS tunnel each new connection
 * costs a slow TLS handshake and a burst of internal RAM, so reuse it across requests. */
static void drop_connection(struct app_backend *b)
{
    if (b->client) {
        esp_http_client_close(b->client);
        esp_http_client_cleanup(b->client);
        b->client = NULL;
    }
}

static esp_err_t prepare(struct app_backend *b, const char *url, esp_http_client_method_t method,
                         int timeout_ms, const char *content_type)
{
    if (!b->client) {
        const esp_http_client_config_t config = {
            .url = url,
            .method = method,
            .timeout_ms = timeout_ms,
            .disable_auto_redirect = true,
            .keep_alive_enable = true,
            /* https:// base URLs (e.g. a cloudflared tunnel) are verified against
             * ESP-IDF's built-in CA bundle; plain http:// ignores this. */
            .crt_bundle_attach = esp_crt_bundle_attach,
        };
        b->client = esp_http_client_init(&config);
        if (!b->client) {
            return ESP_ERR_NO_MEM;
        }
    } else if (esp_http_client_set_url(b->client, url) != ESP_OK ||
               esp_http_client_set_method(b->client, method) != ESP_OK ||
               esp_http_client_set_timeout_ms(b->client, timeout_ms) != ESP_OK) {
        return ESP_FAIL;
    }
    if (content_type) {
        esp_http_client_set_header(b->client, "Content-Type", content_type);
    } else {
        esp_http_client_delete_header(b->client, "Content-Type");
    }
    return ESP_OK;
}

/* Open + send the body. Fails without the server having seen a complete request. */
static esp_err_t send_request(struct app_backend *b, size_t body_len,
                              const body_part_t *parts, size_t part_count)
{
    esp_err_t err = esp_http_client_open(b->client, (int)body_len);
    if (err != ESP_OK) {
        return err == ESP_ERR_HTTP_EAGAIN ? ESP_ERR_TIMEOUT : ESP_FAIL;
    }
    for (size_t i = 0; i < part_count; ++i) {
        const char *p = parts[i].data;
        size_t left = parts[i].len;
        while (left > 0) {
            int written = esp_http_client_write(b->client, p, (int)left);
            if (written <= 0) {
                return ESP_FAIL;
            }
            p += written;
            left -= (size_t)written;
        }
    }
    return ESP_OK;
}

/* Send one request; on success the reply is in b->response (NUL-terminated), length in *out_len. */
static esp_err_t perform(struct app_backend *b, esp_http_client_method_t method, const char *suffix,
                         int timeout_ms, const char *content_type,
                         const body_part_t *parts, size_t part_count, size_t *out_len)
{
    char url[URL_MAX];
    int n = snprintf(url, sizeof(url), "%s/api/v1/stations/%s%s",
                     b->config.base_url, b->config.station_id, suffix);
    if (n < 0 || (size_t)n >= sizeof(url)) {
        return ESP_ERR_INVALID_ARG;
    }
    size_t body_len = 0;
    for (size_t i = 0; i < part_count; ++i) {
        body_len += parts[i].len;
    }

    /* A kept-alive connection may have been closed by the server or tunnel while idle:
     * if sending fails, reconnect once. Safe: the server never got a complete request. */
    esp_err_t err = ESP_FAIL;
    for (int attempt = 0; attempt < 2; ++attempt) {
        err = prepare(b, url, method, timeout_ms, content_type);
        if (err == ESP_OK) {
            err = send_request(b, body_len, parts, part_count);
        }
        if (err == ESP_OK) {
            break;
        }
        drop_connection(b);
    }
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "%s: connect/send failed (%s)", suffix, esp_err_to_name(err));
        return err;
    }

    size_t total = 0;
    if (esp_http_client_fetch_headers(b->client) < 0) {
        err = ESP_FAIL;
    }
    while (err == ESP_OK) {
        if (total >= RESPONSE_MAX - 1) {
            err = ESP_ERR_INVALID_RESPONSE;   /* reply too large */
            break;
        }
        int got = esp_http_client_read(b->client, b->response + total, (int)(RESPONSE_MAX - 1 - total));
        if (got < 0) {
            err = ESP_FAIL;
        } else if (got == 0) {
            break;
        } else {
            total += (size_t)got;
        }
    }
    const int status = esp_http_client_get_status_code(b->client);
    if (err != ESP_OK || !esp_http_client_is_complete_data_received(b->client)) {
        drop_connection(b);          /* unknown connection state: start fresh next time */
    }
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "%s: transfer failed (%s)", suffix, esp_err_to_name(err));
        return err;
    }
    b->response[total] = '\0';
    err = map_status(status);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "%s: HTTP %d %.*s", suffix, status, 120, b->response);
        return err;
    }
    *out_len = total;
    return ESP_OK;
}

static esp_err_t perform_state(struct app_backend *b, esp_http_client_method_t method,
                               const char *suffix, int timeout_ms, const char *content_type,
                               const body_part_t *parts, size_t part_count,
                               app_backend_state_t *out_state)
{
    size_t len = 0;
    esp_err_t err = perform(b, method, suffix, timeout_ms, content_type, parts, part_count, &len);
    return err == ESP_OK ? state_json_parse(b->response, len, out_state) : err;
}

/* Multipart body for photos: [header, jpeg] per photo + trailer. headers must hold
 * count * PART_HEADER_MAX bytes and outlive the request. */
static size_t build_multipart(const char *field, const app_backend_photo_t *photos, size_t count,
                              char *headers, body_part_t *parts)
{
    static const char trailer[] = "\r\n--" MULTIPART_BOUNDARY "--\r\n";
    size_t n = 0;
    for (size_t i = 0; i < count; ++i) {
        char *h = headers + i * PART_HEADER_MAX;
        int len = snprintf(h, PART_HEADER_MAX,
                           "%s--" MULTIPART_BOUNDARY "\r\n"
                           "Content-Disposition: form-data; name=\"%s\"; filename=\"p%u.jpg\"\r\n"
                           "Content-Type: image/jpeg\r\n\r\n",
                           i ? "\r\n" : "", field, (unsigned)i);
        parts[n++] = (body_part_t) {h, (size_t)len};
        parts[n++] = (body_part_t) {photos[i].data, photos[i].len};
    }
    parts[n++] = (body_part_t) {trailer, sizeof(trailer) - 1};
    return n;
}

static esp_err_t post_photos(struct app_backend *b, const char *suffix, const char *field,
                             const app_backend_photo_t *photos, size_t count, int timeout_ms,
                             app_backend_state_t *out_state)
{
    for (size_t i = 0; i < count; ++i) {
        if (!photos[i].data || photos[i].len == 0) {
            return ESP_ERR_INVALID_ARG;
        }
    }
    char *headers = malloc(count * PART_HEADER_MAX);
    if (!headers) {
        return ESP_ERR_NO_MEM;
    }
    body_part_t parts[MAX_PARTS];
    const size_t part_count = build_multipart(field, photos, count, headers, parts);
    esp_err_t err = perform_state(b, HTTP_METHOD_POST, suffix, timeout_ms,
                                  "multipart/form-data; boundary=" MULTIPART_BOUNDARY,
                                  parts, part_count, out_state);
    free(headers);
    return err;
}

/* ---------------- public API ---------------- */

esp_err_t app_backend_create(const app_backend_config_t *config, app_backend_handle_t *out_handle)
{
    if (!out_handle) {
        return ESP_ERR_INVALID_ARG;
    }
    *out_handle = NULL;
    if (!config || strncmp(config->base_url, "http", 4) != 0 ||
            !memchr(config->station_id, '\0', sizeof(config->station_id)) ||
            !valid_station_id(config->station_id)) {
        return ESP_ERR_INVALID_ARG;
    }
    struct app_backend *b = calloc(1, sizeof(*b));
    char *response = malloc(RESPONSE_MAX);
    if (!b || !response) {
        free(b);
        free(response);
        return ESP_ERR_NO_MEM;
    }
    b->config = *config;
    b->config.base_url[sizeof(b->config.base_url) - 1] = '\0';
    size_t url_len = strlen(b->config.base_url);
    if (url_len > 0 && b->config.base_url[url_len - 1] == '/') {
        b->config.base_url[url_len - 1] = '\0';
    }
    b->response = response;
    ESP_LOGI(TAG, "backend %s, station %s", b->config.base_url, b->config.station_id);
    *out_handle = b;
    return ESP_OK;
}

esp_err_t app_backend_get_state(app_backend_handle_t handle, app_backend_state_t *out_state)
{
    if (!handle || !out_state) {
        return ESP_ERR_INVALID_ARG;
    }
    return perform_state(handle, HTTP_METHOD_GET, "/state", TIMEOUT_SHORT_MS, NULL, NULL, 0, out_state);
}

esp_err_t app_backend_post_label(app_backend_handle_t handle, const app_backend_photo_t *photo,
                                 app_backend_state_t *out_state)
{
    if (!handle || !photo || !out_state) {
        return ESP_ERR_INVALID_ARG;
    }
    return post_photos(handle, "/label", "photo", photo, 1, TIMEOUT_LABEL_MS, out_state);
}

esp_err_t app_backend_post_inspection(app_backend_handle_t handle, const app_backend_photo_t *photos,
                                      size_t count, app_backend_state_t *out_state)
{
    if (!handle || !photos || !out_state || count == 0 || count > APP_BACKEND_MAX_PHOTOS) {
        return ESP_ERR_INVALID_ARG;
    }
    return post_photos(handle, "/inspect", "photos", photos, count, TIMEOUT_INSPECT_MS, out_state);
}

esp_err_t app_backend_post_action(app_backend_handle_t handle, app_backend_action_t action,
                                  app_backend_state_t *out_state)
{
    static const char *const suffix[] = {
        [APP_BACKEND_ACTION_NEXT] = "/next",
        [APP_BACKEND_ACTION_REPEAT] = "/repeat",
        [APP_BACKEND_ACTION_ABORT] = "/abort",
    };
    if (!handle || !out_state || action < APP_BACKEND_ACTION_NEXT || action > APP_BACKEND_ACTION_ABORT) {
        return ESP_ERR_INVALID_ARG;
    }
    return perform_state(handle, HTTP_METHOD_POST, suffix[action], TIMEOUT_SHORT_MS, NULL, NULL, 0,
                         out_state);
}

esp_err_t app_backend_post_override(app_backend_handle_t handle, const char *pin,
                                    app_backend_state_t *out_state)
{
    if (!handle || !pin || !out_state) {
        return ESP_ERR_INVALID_ARG;
    }
    size_t len = strnlen(pin, PIN_MAX + 1);
    if (len == 0 || len > PIN_MAX) {
        return ESP_ERR_INVALID_ARG;
    }
    for (size_t i = 0; i < len; ++i) {
        if (!isdigit((unsigned char)pin[i])) {
            return ESP_ERR_INVALID_ARG;   /* digits only: no JSON escaping needed */
        }
    }
    char body[32];
    int n = snprintf(body, sizeof(body), "{\"pin\":\"%s\"}", pin);
    const body_part_t part = {body, (size_t)n};
    return perform_state(handle, HTTP_METHOD_POST, "/override", TIMEOUT_SHORT_MS,
                         "application/json", &part, 1, out_state);
}

esp_err_t app_backend_get_voice(app_backend_handle_t handle, app_agora_join_params_t *out_params)
{
    if (!handle || !out_params) {
        return ESP_ERR_INVALID_ARG;
    }
    size_t len = 0;
    esp_err_t err = perform(handle, HTTP_METHOD_GET, "/voice", TIMEOUT_VOICE_MS, NULL, NULL, 0, &len);
    return err == ESP_OK ? state_json_parse_voice(handle->response, len, out_params) : err;
}

esp_err_t app_backend_destroy(app_backend_handle_t *handle)
{
    if (!handle) {
        return ESP_ERR_INVALID_ARG;
    }
    if (*handle) {
        drop_connection(*handle);
        free((*handle)->response);
        free(*handle);
        *handle = NULL;
    }
    return ESP_OK;
}
