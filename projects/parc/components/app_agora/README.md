# app_agora — Agora voice part

**Owner:** agora voice. **Contract:** [`include/app_agora.h`](include/app_agora.h), described in
[docs/parc/interfaces.md](../../../../docs/parc/interfaces.md#app_agora-agora).

Owns the real-time voice link on the device: microphone capture, speaker playback,
and the Agora RTC channel. It receives ready-made join parameters (app ID, channel,
token, uid) from `app_session` — it never talks to our backend and never touches the UI.

## Current state

`app_agora.c` is a **stub**: `join()` reports `JOINED` at once and streams nothing. It
lets everyone else build and test the full flow today. Replace it without changing the
header.

## Threading and lifetime

- `create()` once after Wi-Fi is connected; the handle lives until reboot.
- `join()` / `leave()` are non-blocking; results arrive through `on_state`.
- Callbacks run on an Agora-owned task; they must not block or re-enter `app_agora`.
- `destroy()` leaves the channel if needed.

## TODO (agora)

1. Confirm which Agora device SDK supports the **ESP32-S31** (RISC-V) with this ESP-IDF
   (`7b9cc1a`); prebuilt SDK libraries are architecture-specific. Record the result in
   [docs/parc/agora.md](../../../../docs/parc/agora.md).
2. Bring up mic + speaker through the BSP (`esp-mosaico-bsp`, `esp_codec_dev`).
3. Implement join/leave/mute with the SDK; map SDK events to `app_agora_state_t`.
4. Report agent speech start/stop through `on_remote_speaking`.
5. Test against a session from the backend in mock or real mode (see `backend/README.md`).
