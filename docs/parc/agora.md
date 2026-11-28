# Agora voice guide

**You own:** `projects/parc/components/app_agora/` — mic, speaker and the Agora RTC
channel on the device.
**Your contract:** [interfaces.md § app_agora](interfaces.md#app_agora-agora).

## How it fits

The AI agent (speech-to-text → LLM → text-to-speech) runs in **Agora's cloud**. The
backend starts it in a channel and hands the device `{app_id, channel, token, uid}`.
Your job is to join that channel from the device and stream audio both ways. You never
call the backend and never touch the UI.

## Loop

```sh
. ~/esp/esp-idf/export.sh
idf.py -C projects/parc app          # build check
python mosaico.py iris system-update --project projects/parc   # install on the board
python mosaico.py iris logs --project projects/parc --timeout 20
```

Until the backend's real mode works, get a temporary token for a test channel from the
Agora console and hard-code it in a local test (don't commit secrets).

## Tasks

1. **First, check SDK support:** find an Agora device SDK that runs on the ESP32-S31
   (RISC-V) with ESP-IDF `7b9cc1a`. Write what you found here. If none fits, tell the
   team at once — the fallback is relaying audio through the laptop (bigger change).
2. Mic + speaker through the BSP (`esp-mosaico-bsp`, `esp_codec_dev`).
3. Replace the stub in `app_agora.c`: join/leave/mute, map SDK events to
   `app_agora_state_t`, report agent speech via `on_remote_speaking`.
4. Add the SDK as a dependency of `app_agora` only (its `CMakeLists.txt` /
   `idf_component.yml`).

## Findings

_(fill in: SDK name/version, ESP32-S31 support, sample rate/codec, memory use)_
