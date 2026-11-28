# app_backend — Backend part (device side)

**Owner:** backend. **Contract:** [`include/app_backend.h`](include/app_backend.h) and the
HTTP API in [docs/parc/interfaces.md](../../../../docs/parc/interfaces.md#http-api-backend).

The device's only door to `backend/`: fetch station state, upload label and box photos
(multipart JPEG), send next / repeat / abort / override, and get Agora join parameters.
Replies are parsed into `app_backend_state_t` (`state_json.c`, cJSON). No UI, no audio.

- **Threading:** not thread-safe; one owner (the `app_session` worker task). Every call
  blocks (5–90 s timeouts, see the header). Never call from UI/Agora callbacks.
- **Memory:** owns an 8 KB reply buffer; `app_backend_state_t` is ~2 KB, so callers keep
  it in heap-owned context, not on a task stack.
- **Errors:** 409 → `ESP_ERR_INVALID_STATE`, photo rejected → `ESP_ERR_INVALID_SIZE`,
  network → `ESP_ERR_TIMEOUT`/`ESP_FAIL`, bad JSON → `ESP_ERR_INVALID_RESPONSE`. On error the
  output is unchanged. Business problems come back as `ESP_OK` with `has_alert`.
- **Dependencies:** `esp_http_client`, `espressif/cjson` (via `idf_component.yml`), `app_agora`
  (join-params type only).

```c
app_backend_config_t cfg = {.base_url = "http://192.168.1.10:8000", .station_id = "st1"};
app_backend_handle_t backend;
ESP_ERROR_CHECK(app_backend_create(&cfg, &backend));
app_backend_state_t *state = calloc(1, sizeof(*state));
if (app_backend_get_state(backend, state) == ESP_OK) { /* render */ }
```

Host test of the JSON parsing (real backend output): `test/host/run.sh`.
