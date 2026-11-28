# app_backend — Backend part (device side)

**Owner:** backend. **Contract:** [`include/app_backend.h`](include/app_backend.h) and the
HTTP API in [docs/parc/interfaces.md](../../../../docs/parc/interfaces.md#http-api-backend).

The device's only door to our server in [`backend/`](../../../../backend). It turns
"start a conversation" into join parameters for `app_agora`, and "stop" into a cleanup
call. It does not touch the UI or audio.

## Current state

`app_backend.c` is a **stub** that returns the same fake session as the server's mock
mode, without any network I/O.

## Threading

`start_session` / `stop_session` block (HTTP). Call them only from the `app_session`
worker task — never from UI or Agora callbacks.

## TODO (backend)

1. Implement both calls with `esp_http_client` and a JSON parser (in ESP-IDF 6.x cJSON is
   the managed component `espressif/cjson`; add it to `main/idf_component.yml`).
2. Timeouts: 10 s per request; map HTTP/JSON failures to `esp_err_t` (document the mapping).
3. Decide where `base_url` comes from (Kconfig option or NVS); it's set in `main/main.c`.
4. Use HTTPS + an auth header before shipping (see docs/parc/backend.md).
