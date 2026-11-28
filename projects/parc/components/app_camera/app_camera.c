// SPDX-License-Identifier: Apache-2.0
/*
 * Camera photos as JPEG for app_session (labels at stages 1/4, the open box at stage 3).
 *
 * Real camera (default): the BSP camera module in the LEFT slot streams UYVY frames;
 * the stream runs only while a photo is taken (start -> drop a few frames so
 * auto-exposure settles -> take one -> stop), so it does not compete with the display
 * for memory bandwidth between photos. The frame is encoded with esp_new_jpeg straight
 * from UYVY into a reusable PSRAM buffer.
 *
 * CONFIG_PARC_CAMERA_FAKE: every photo is the built-in ORD-2000 demo label instead.
 *
 * Threading: one owner task (app_session); capture blocks for ~0.5-1.5 s.
 */
#include "app_camera.h"

#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_jpeg_enc.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "mosaico_module_camera.h"
#include "sdkconfig.h"

static const char *TAG = "app_camera";

#define CAMERA_DISCOVERY_TIMEOUT_MS 2000
#define CAMERA_FRAME_TIMEOUT_MS     1500
#define JPEG_MIN_BUFFER_BYTES       (256 * 1024)

extern const uint8_t test_label_start[] asm("_binary_label_ord2000_jpg_start");
extern const uint8_t test_label_end[] asm("_binary_label_ord2000_jpg_end");

struct app_camera {
    bool fake;
    bool photo_out;
    mosaico_camera_handle_t camera;   /* NULL in fake mode */
    uint8_t *jpeg;                    /* PSRAM, reused for every photo */
    size_t jpeg_capacity;
};

static esp_err_t open_camera(struct app_camera *cam)
{
    mosaico_camera_config_t config = MOSAICO_CAMERA_DEFAULT_CONFIG();
    config.discovery_timeout_ms = CAMERA_DISCOVERY_TIMEOUT_MS;
    config.frame_timeout_ms = CAMERA_FRAME_TIMEOUT_MS;
    config.buffer_count = CONFIG_PARC_CAMERA_BUFFERS;
    config.width = CONFIG_PARC_CAMERA_WIDTH;     /* 0 = sensor's Kconfig default */
    config.height = CONFIG_PARC_CAMERA_HEIGHT;
    esp_err_t err = mosaico_camera_new(&config, &cam->camera);
    if (err == ESP_OK) {
        err = mosaico_camera_open(cam->camera);
    }
    if (err != ESP_OK) {
        if (cam->camera) {
            mosaico_camera_del(cam->camera);
            cam->camera = NULL;
        }
        return err;
    }
    /* Stream continuously from open, exactly like the BSP camera_photo_app example. */
    err = mosaico_camera_start_stream(cam->camera);
    if (err != ESP_OK) {
        mosaico_camera_close(cam->camera);
        mosaico_camera_del(cam->camera);
        cam->camera = NULL;
        return err;
    }
    mosaico_camera_info_t info = {0};
    if (mosaico_camera_get_info(cam->camera, &info) == ESP_OK) {
        ESP_LOGI(TAG, "camera ready: %ux%u, %u buffers", (unsigned)info.width,
                 (unsigned)info.height, (unsigned)info.buffer_count);
        /* UYVY is 2 bytes/pixel; a JPEG is far smaller, so half the raw size is ample. */
        size_t need = (size_t)info.width * info.height;
        cam->jpeg_capacity = need > JPEG_MIN_BUFFER_BYTES ? need : JPEG_MIN_BUFFER_BYTES;
    } else {
        cam->jpeg_capacity = 1024 * 768;
    }
    cam->jpeg = heap_caps_malloc(cam->jpeg_capacity, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!cam->jpeg) {
        mosaico_camera_close(cam->camera);
        mosaico_camera_del(cam->camera);
        cam->camera = NULL;
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

esp_err_t app_camera_create(app_camera_handle_t *out_handle)
{
    if (!out_handle) {
        return ESP_ERR_INVALID_ARG;
    }
    *out_handle = NULL;
    struct app_camera *cam = calloc(1, sizeof(*cam));
    if (!cam) {
        return ESP_ERR_NO_MEM;
    }
#if CONFIG_PARC_CAMERA_FAKE
    cam->fake = true;
    ESP_LOGW(TAG, "FAKE camera (CONFIG_PARC_CAMERA_FAKE): every photo is the ORD-2000 label");
#else
    esp_err_t err = open_camera(cam);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "no camera module in the LEFT slot (%s)", esp_err_to_name(err));
        free(cam);
        return err == ESP_ERR_NO_MEM ? err : ESP_ERR_NOT_FOUND;
    }
#endif
    *out_handle = cam;
    return ESP_OK;
}

static esp_err_t encode_uyvy(struct app_camera *cam, const mosaico_camera_frame_t *frame,
                             size_t *out_len)
{
    if (frame->pixel_format != V4L2_PIX_FMT_UYVY) {
        ESP_LOGE(TAG, "unsupported pixel format 0x%08x", (unsigned)frame->pixel_format);
        return ESP_ERR_NOT_SUPPORTED;
    }
    if (frame->bytes_per_line && frame->bytes_per_line != frame->width * 2U) {
        ESP_LOGE(TAG, "padded camera rows (%u bytes for %u px) not supported",
                 (unsigned)frame->bytes_per_line, (unsigned)frame->width);
        return ESP_ERR_NOT_SUPPORTED;
    }
    jpeg_enc_config_t config = DEFAULT_JPEG_ENC_CONFIG();
    config.width = (int)frame->width;
    config.height = (int)frame->height;
    config.src_type = JPEG_PIXEL_FORMAT_CbYCrY;     /* = V4L2 UYVY */
    config.subsampling = JPEG_SUBSAMPLE_420;
    config.quality = CONFIG_PARC_CAMERA_JPEG_QUALITY;

    jpeg_enc_handle_t encoder = NULL;
    if (jpeg_enc_open(&config, &encoder) != JPEG_ERR_OK) {
        return ESP_ERR_NO_MEM;
    }
    int size = 0;
    const jpeg_error_t ret = jpeg_enc_process(encoder, (const uint8_t *)frame->data,
                                              (int)(frame->width * frame->height * 2U),
                                              cam->jpeg, (int)cam->jpeg_capacity, &size);
    jpeg_enc_close(encoder);
    if (ret != JPEG_ERR_OK || size <= 0) {
        ESP_LOGE(TAG, "JPEG encode failed (%d)", (int)ret);
        return ESP_FAIL;
    }
    *out_len = (size_t)size;
    return ESP_OK;
}

static esp_err_t capture_real(struct app_camera *cam, size_t *out_len)
{
    const int64_t start = esp_timer_get_time();
    /* The stream is already running: drop buffered (stale) frames, take a fresh one. */
    esp_err_t err = ESP_OK;
    if (CONFIG_PARC_CAMERA_SETTLE_FRAMES > 0) {
        err = mosaico_camera_discard_frames(cam->camera, CONFIG_PARC_CAMERA_SETTLE_FRAMES);
    }
    mosaico_camera_frame_t frame = {0};
    if (err == ESP_OK) {
        err = mosaico_camera_get_frame(cam->camera, &frame);
    }
    if (err == ESP_OK) {
        err = encode_uyvy(cam, &frame, out_len);
        const esp_err_t ret = mosaico_camera_return_frame(cam->camera, &frame);
        if (err == ESP_OK) {
            err = ret;
        }
    }
    if (err == ESP_OK) {
        ESP_LOGI(TAG, "photo %ux%u -> %u-byte JPEG in %d ms", (unsigned)frame.width,
                 (unsigned)frame.height, (unsigned)*out_len,
                 (int)((esp_timer_get_time() - start) / 1000));
    } else {
        mosaico_camera_pipeline_stats_t stats = {0};
        mosaico_camera_get_pipeline_stats(cam->camera, &stats);
        ESP_LOGW(TAG, "capture failed: %s (streaming=%d buffers=%u outstanding=%u)",
                 esp_err_to_name(err), (int)stats.streaming, (unsigned)stats.buffer_count,
                 (unsigned)stats.outstanding_count);
    }
    return err;
}

esp_err_t app_camera_capture(app_camera_handle_t handle, app_camera_shot_t shot,
                             app_camera_photo_t *out_photo)
{
    (void)shot;   /* same settings for labels and parcels for now (no flash) */
    if (!handle || !out_photo) {
        return ESP_ERR_INVALID_ARG;
    }
    if (handle->photo_out) {
        return ESP_ERR_INVALID_STATE;
    }
    if (handle->fake) {
        *out_photo = (app_camera_photo_t) {
            .data = test_label_start,
            .len = (size_t)(test_label_end - test_label_start),
        };
        handle->photo_out = true;
        return ESP_OK;
    }
    size_t len = 0;
    esp_err_t err = capture_real(handle, &len);
    if (err != ESP_OK) {
        return err;
    }
    *out_photo = (app_camera_photo_t) {.data = handle->jpeg, .len = len};
    handle->photo_out = true;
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
    struct app_camera *cam = *handle;
    if (cam) {
        if (cam->camera) {
            mosaico_camera_stop_stream(cam->camera);
            mosaico_camera_close(cam->camera);
            mosaico_camera_del(cam->camera);
        }
        heap_caps_free(cam->jpeg);
        free(cam);
        *handle = NULL;
    }
    return ESP_OK;
}
