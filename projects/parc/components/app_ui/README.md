# app_ui — Frontend part

**Owner:** frontend. **Contract:** [`include/app_ui.h`](include/app_ui.h), described in
[docs/parc/interfaces.md](../../../../docs/parc/interfaces.md#app_ui-frontend).

Owns everything drawn on the 480×480 screen: the GSP scene in `ui/`, fonts, and the
C controller that reacts to touches. It is the same controller on the device and in the
simulator. It depends only on the public ESP-GSP API and the bindings generated from
`ui/main.json`; it never includes Agora, backend, display, BSP or `main` headers.

| Path | Purpose |
| --- | --- |
| `ui/main.json` | Authored GSP scene (still the Hello World template — replace it) |
| `ui/fonts/` | Fonts used by the scene |
| `app_ui.c` | Controller: touch events → `app_ui_action_t`; status/message → scene setters |
| `host/` | Simulator adapter; fakes the session so every status can be tested without a board |

## Contract summary

- `app_ui_create(ui, callbacks, &handle)` — once at startup. `callbacks` may be NULL.
- User input is reported via `callbacks->on_action(APP_UI_ACTION_TALK_START | _STOP)`.
  It runs on the GSP render task: the handler must not block.
- `app_ui_set_status()` / `app_ui_set_message()` are callable from **any task**. Their
  implementation may only call generated `gsp_*_set_*` setters (thread-safe) and the
  atomic status field. Do not mutate other controller fields there.
- `app_ui_destroy()` requires dispatch to be quiesced first; the device keeps the UI
  alive until reboot.

## Work in the simulator

```sh
. ~/esp/esp-idf/export.sh
idf.py -C projects/parc -D IDF_TARGET=esp32s31 reconfigure   # first time only
python mosaico.py project sim --project projects/parc --interactive
```

Pressing the template button toggles between `TALK_START` and `TALK_STOP`; the host
adapter answers with `LISTENING` / `IDLE`. Edit `host/platform_pc.c` to fake other
statuses (e.g. `SPEAKING`, `ERROR`) while designing them.

## TODO (frontend)

- Design the real screens for every `app_ui_status_t` and replace the template scene.
- Implement `app_ui_set_status()` / `app_ui_set_message()` with scene setters.
- Replace the template button with the real talk control.
