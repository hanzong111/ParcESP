// SPDX-License-Identifier: Apache-2.0
#pragma once

/*
 * app_backend — BACKEND part: the device's HTTP client for backend/.
 * Wire format: docs/parc/interfaces.md#http-api-backend. Changing this header or the
 * HTTP API: update docs/parc/interfaces.md in the same commit and tell the team.
 *
 * Threading: NOT thread-safe. One owner (the app_session worker task) makes all calls.
 * Every call blocks on HTTP; never call from UI, Agora or ISR context.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "app_agora.h"
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define APP_BACKEND_URL_MAX        128  /**< Bytes incl. NUL, e.g. "http://192.168.1.10:8000". */
#define APP_BACKEND_STATION_ID_MAX 33   /**< Bytes incl. NUL; [A-Za-z0-9_-]{1,32}. */
#define APP_BACKEND_ID_MAX         32   /**< Order IDs, SKUs, alert codes. */
#define APP_BACKEND_NAME_MAX       64   /**< Product names, packer. */
#define APP_BACKEND_VARIANT_MAX    48
#define APP_BACKEND_MESSAGE_MAX    192  /**< Alert message / inspection notes. */
#define APP_BACKEND_MAX_LINES      8    /**< Extra order lines are dropped (truncated flag). */
#define APP_BACKEND_MAX_PHOTOS     3

typedef struct app_backend *app_backend_handle_t;

typedef struct {
    char base_url[APP_BACKEND_URL_MAX];
    char station_id[APP_BACKEND_STATION_ID_MAX];
} app_backend_config_t;

typedef enum {
    APP_BACKEND_STAGE_SCAN_LABEL = 0,  /**< Stage 1 (and idle between parcels). */
    APP_BACKEND_STAGE_PACKING,         /**< Stage 2. */
    APP_BACKEND_STAGE_INSPECTION,      /**< Stage 3 after a failed attempt. */
    APP_BACKEND_STAGE_FINAL_SCAN,      /**< Stage 4. */
    APP_BACKEND_STAGE_UNKNOWN,         /**< Newer backend sent a stage we don't know. */
} app_backend_stage_t;

typedef struct {
    char sku[APP_BACKEND_ID_MAX];
    char name[APP_BACKEND_NAME_MAX];
    char variant[APP_BACKEND_VARIANT_MAX];
    uint16_t qty;                      /**< Required units. */
    uint16_t seen;                     /**< Units seen by the last inspection (0 if none). */
    bool has_image;                    /**< GET /api/v1/products/{sku}/image is available. */
} app_backend_line_t;

/** Photo the voice agent asked the device to take (state "capture.kind"). */
typedef enum {
    APP_BACKEND_CAPTURE_NONE = 0,
    APP_BACKEND_CAPTURE_LABEL,         /**< Label photo -> post_label (stage 1 or 4). */
    APP_BACKEND_CAPTURE_PARCEL,        /**< Open-box photo -> post_inspection. */
} app_backend_capture_t;

/** Parsed GET /state. ~2 KB: keep instances in owned heap memory, not on a task stack. */
typedef struct {
    uint32_t version;                  /**< Changes on every backend state change. */
    app_backend_stage_t stage;
    bool busy;                         /**< Inspection running; actions return INVALID_STATE. */
    char packer[APP_BACKEND_NAME_MAX];
    char order_id[APP_BACKEND_ID_MAX]; /**< "" when no parcel. */

    uint8_t line_count;
    bool lines_truncated;
    app_backend_line_t lines[APP_BACKEND_MAX_LINES];
    uint8_t packing_index;             /**< Current line; == packing_total when done. */
    uint8_t packing_total;
    bool packing_done;

    bool has_inspection;
    bool inspection_passed;
    bool inspection_overridden;
    uint8_t inspection_attempt;
    float inspection_confidence;       /**< 0..1 */
    char inspection_unexpected[APP_BACKEND_MESSAGE_MAX];  /**< Joined with ", "; "" none. */
    char inspection_notes[APP_BACKEND_MESSAGE_MAX];       /**< Model's short note; "" none. */

    bool has_alert;
    char alert_code[APP_BACKEND_ID_MAX];       /**< e.g. "cancelled", "mismatch". */
    char alert_message[APP_BACKEND_MESSAGE_MAX];

    bool has_last_result;              /**< A parcel was just recorded (stage 5). */
    char last_order_id[APP_BACKEND_ID_MAX];
    bool last_overridden;

    /** Voice asked for a photo ("take the photo" / "next"). Serve each capture_seq once. */
    app_backend_capture_t capture;
    uint32_t capture_seq;
} app_backend_state_t;

typedef enum {
    APP_BACKEND_ACTION_NEXT = 0,
    APP_BACKEND_ACTION_REPEAT,
    APP_BACKEND_ACTION_ABORT,
} app_backend_action_t;

typedef struct {
    const uint8_t *data;               /**< JPEG, borrowed for the call. */
    size_t len;                        /**< ≤ 2 MB (backend limit); aim for ~1280 px, ≤ 1 MB. */
} app_backend_photo_t;

/*
 * Errors (all calls): ESP_ERR_INVALID_ARG bad arguments; ESP_ERR_NO_MEM;
 * ESP_ERR_TIMEOUT / ESP_FAIL network or HTTP 5xx; ESP_ERR_INVALID_STATE HTTP 409
 * (wrong stage or busy); ESP_ERR_INVALID_SIZE HTTP 413/400 (photo rejected);
 * ESP_ERR_INVALID_RESPONSE unparseable reply. On error *out_state is unchanged.
 * Business problems (cancelled order, failed inspection, ...) are ESP_OK with has_alert.
 */

/** Create the client; config is copied. No network I/O. */
esp_err_t app_backend_create(const app_backend_config_t *config, app_backend_handle_t *out_handle);

/** GET /api/v1/stations/{id}/state (timeout 5 s). */
esp_err_t app_backend_get_state(app_backend_handle_t handle, app_backend_state_t *out_state);

/** POST .../label: stage 1 or 4 (timeout 30 s: may use the vision fallback). */
esp_err_t app_backend_post_label(app_backend_handle_t handle, const app_backend_photo_t *photo,
                                 app_backend_state_t *out_state);

/** POST .../inspect with 1..3 photos: stage 3 (timeout 90 s). */
esp_err_t app_backend_post_inspection(app_backend_handle_t handle, const app_backend_photo_t *photos,
                                      size_t count, app_backend_state_t *out_state);

/** POST .../next | repeat | abort (timeout 5 s). */
esp_err_t app_backend_post_action(app_backend_handle_t handle, app_backend_action_t action,
                                  app_backend_state_t *out_state);

/** POST .../override {"pin": pin} (timeout 5 s). A wrong PIN is ESP_OK with alert "wrong_pin". */
esp_err_t app_backend_post_override(app_backend_handle_t handle, const char *pin,
                                    app_backend_state_t *out_state);

/** GET .../voice: Agora join params for this station; starts its agent (timeout 20 s). */
esp_err_t app_backend_get_voice(app_backend_handle_t handle, app_agora_join_params_t *out_params);

esp_err_t app_backend_destroy(app_backend_handle_t *handle);

#ifdef __cplusplus
}
#endif
