// SPDX-License-Identifier: Apache-2.0
/*
 * STUB: returns a built-in photo of the QR label for demo order ORD-1001 for every shot,
 * so the full flow runs against the backend before the real camera code exists
 * (mock vision passes any inspection photo).
 * TODO(camera owner): capture with mosaico_module_camera (esp-mosaico-bsp, UYVY) and
 * encode to JPEG with esp_driver_jpeg; keep include/app_camera.h unchanged.
 */
#include "app_camera.h"

#include <stdbool.h>
#include <stdlib.h>

#include "esp_log.h"

static const char *TAG = "app_camera";

extern const uint8_t test_label_start[] asm("_binary_label_ord1001_jpg_start");
extern const uint8_t test_label_end[] asm("_binary_label_ord1001_jpg_end");

struct app_camera {
    bool photo_out;
};

esp_err_t app_camera_create(app_camera_handle_t *out_handle)
{
    if (!out_handle) {
        return ESP_ERR_INVALID_ARG;
    }
    *out_handle = calloc(1, sizeof(struct app_camera));
    if (!*out_handle) {
        return ESP_ERR_NO_MEM;
    }
    ESP_LOGW(TAG, "STUB camera: every photo is the built-in ORD-1001 label");
    return ESP_OK;
}

esp_err_t app_camera_capture(app_camera_handle_t handle, app_camera_shot_t shot,
                             app_camera_photo_t *out_photo)
{
    (void)shot;
    if (!handle || !out_photo) {
        return ESP_ERR_INVALID_ARG;
    }
    if (handle->photo_out) {
        return ESP_ERR_INVALID_STATE;
    }
    handle->photo_out = true;
    *out_photo = (app_camera_photo_t) {
        .data = test_label_start,
        .len = (size_t)(test_label_end - test_label_start),
    };
    return ESP_OK;
}

void app_camera_release(app_camera_handle_t handle, app_camera_photo_t *photo)
{
    if (handle) {
        handle->photo_out = false;
    }
    if (photo) {
        *photo = (app_camera_photo_t) {0};
    }
}

esp_err_t app_camera_destroy(app_camera_handle_t *handle)
{
    if (!handle) {
        return ESP_ERR_INVALID_ARG;
    }
    free(*handle);
    *handle = NULL;
    return ESP_OK;
}
