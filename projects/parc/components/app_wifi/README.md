# app_wifi — station Wi-Fi (Backend part)

**Owner:** backend. Connects as a Wi-Fi station with the credentials saved in Vibe Mode
(`app_config_load_wifi()` in `main`) and reconnects in the background (2 s delay).
Credentials are copied into the driver with `WIFI_STORAGE_RAM` and cleared from the
local config; the caller clears its own copy.

- **Singleton** (ESP-IDF's Wi-Fi driver is global): `app_wifi_start()` once from task
  context; `app_wifi_is_connected()` / `app_wifi_wait_connected()` from any task.
- Tolerates an already-initialised netif / default event loop.
- `app_session` does not wait for Wi-Fi: it shows "offline" until the backend answers.

Set Wi-Fi in Vibe Mode (see [docs/device-modes.md](../../../../docs/device-modes.md)).
