# app_camera — camera photos (owner to be decided)

**Contract:** [`include/app_camera.h`](include/app_camera.h). Gives `app_session` one JPEG
per call: `APP_CAMERA_SHOT_LABEL` (shipping label, stages 1/4) or
`APP_CAMERA_SHOT_PARCEL` (open box, stage 3). Aim for ~1280 px longest side, ≤ 1 MB.
Not thread-safe; one owner task; release each photo before the next capture.

**Stub today:** every capture returns the built-in `test_images/label_ord1001.jpg` (a QR
label for demo order `ORD-1001`). With the backend in mock mode this walks the whole flow:
scan → pack → inspect (mock passes) → final scan → recorded.

## TODO (owner)

1. Capture with `mosaico_module_camera` (esp-mosaico-bsp; camera module in the **left**
   slot; UYVY frames — see the BSP `camera_photo_app` example).
2. Encode to JPEG with `esp_driver_jpeg` (hardware encoder), buffer in PSRAM.
3. Label shots: close focus, no flash; parcel shots: wide, flash allowed.
4. Return `ESP_ERR_NOT_FOUND` when no camera module is attached.
