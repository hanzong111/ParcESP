// SPDX-License-Identifier: Apache-2.0
#pragma once

/*
 * app_camera — JPEG photos from the Mosaico camera module (left slot).
 * OWNER: to be decided (frontend or backend); see docs/parc/interfaces.md#app_camera.
 * Changing this header: update docs/parc/interfaces.md in the same commit and tell the team.
 *
 * Threading: not thread-safe; one owner task (app_session). Capture blocks.
 */

#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct app_camera *app_camera_handle_t;

typedef struct {
    const uint8_t *data;   /**< JPEG bytes, owned by app_camera until app_camera_release(). */
    size_t len;
} app_camera_photo_t;

typedef enum {
    APP_CAMERA_SHOT_LABEL = 0,   /**< Shipping label (stage 1/4): sharp, close-up. */
    APP_CAMERA_SHOT_PARCEL,      /**< Open box (stage 3): wide, flash allowed. */
} app_camera_shot_t;

/** Detect and start the camera. ESP_ERR_NOT_FOUND if no camera module is attached. */
esp_err_t app_camera_create(app_camera_handle_t *out_handle);

/** Take one JPEG (aim: longest side ~1280 px, ≤ 1 MB). Release before the next capture. */
esp_err_t app_camera_capture(app_camera_handle_t handle, app_camera_shot_t shot,
                             app_camera_photo_t *out_photo);

/** Give the photo buffer back; clears *photo. */
void app_camera_release(app_camera_handle_t handle, app_camera_photo_t *photo);

esp_err_t app_camera_destroy(app_camera_handle_t *handle);

#ifdef __cplusplus
}
#endif
