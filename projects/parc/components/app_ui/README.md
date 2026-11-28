# app_ui — Frontend part

**Owner:** frontend. **Contracts:** [`include/app_ui.h`](include/app_ui.h) (voice status) and
[`include/app_ui_station.h`](include/app_ui_station.h) (packing-station screen), described in
[docs/parc/interfaces.md](../../../../docs/parc/interfaces.md#app_ui-frontend).
Guide: [docs/parc/frontend.md](../../../../docs/parc/frontend.md).

Owns everything drawn on the 480×480 screen. The backend owns the five-stage packing
workflow; this component draws its station state, turns taps into requests
(label photo, next, repeat, inspect, supervisor override, abort), and shows the voice chip
and toasts. The same C code runs on the device and in the simulator.

| Path | Purpose |
| --- | --- |
| `ui/build_scene.py` | Generates `ui/main.json` (edit this, then run it) |
| `ui/fonts/` | DejaVu Sans fonts used by the scene |
| `src/station_model.c` | Pure screen model (which screen, PIN, summary) |
| `src/station_view.c` | Renders the model with generated setters |
| `app_ui.c` | Controller: state mailbox, pump timer, touch → requests / voice actions |
| `host/` | Simulator: fake backend station + app_session stand-in + SIM sheet |
| `test/` | Host unit tests (`test/run_tests.sh`) |

## Contract summary

- `app_ui_create(ui, callbacks, &handle)`: once at startup. The voice chip reports
  `APP_UI_ACTION_TALK_START | _STOP` via `on_action` (unchanged).
- `app_ui_set_status()` / `app_ui_set_message()`: any task; applied by the 50 ms pump.
- `app_ui_station_set_handler()` + `app_ui_station_set_state()` +
  `app_ui_station_request_failed()`: the packing screen (see interfaces.md).
- `app_ui_destroy()` requires dispatch to be quiesced first; the device keeps the UI
  alive until reboot.

## Work in the simulator

```sh
. ~/esp/esp-idf/export.sh
idf.py -C projects/parc -D IDF_TARGET=esp32s31 reconfigure   # first time only
python mosaico.py project sim --project projects/parc --interactive
```

Tap the amber **SIM** pill to choose label, vision and failure outcomes (supervisor PIN
`0000`). The device firmware never shows it.
