# app_agora

The station controller passes the numeric UID, App ID, channel and token from
`GET /api/v1/stations/{id}/voice` to this component. The RTC connection stays
open across packing and QA while the voice chip is enabled. The device publishes
G.722 audio from its microphone and plays decoded PCM from the backend agent
(UID 9000). No audio goes through ParcESP's HTTP backend.

The component owns one RTC handle. Create after the BSP is available. The
first real join initializes RTSA for one App ID. An initialization failure or
App ID change requires a restart. Join and leave run on the control task.
Callbacks into the station are dispatched there and must not block or reenter
the component. The playback task uses a bounded queue. Destroy waits for both
tasks before closing the BSP codec handles. The SDK cannot be initialized a
second time in the same boot.

The Mosaico BSP supplies the ES8311 and I2S pins. I2S runs in stereo at 16 kHz
with 256x MCLK. Capture takes the microphone slot, and playback duplicates
mono into both slots. RTSA uses 60 ms PCM packets. Cloud AEC is disabled
because this path sends mono without a synchronized speaker reference.

## Dependencies

`third_party/agora_rtc` and `third_party/aosl` come from
[junlon2006/mybot-esp32s31 at 81b34709](https://github.com/junlon2006/mybot-esp32s31/tree/81b34709d3a3fe2e1e9cbb0aef0e1c799326e1bb/components/mybot_stack).
The local manifest registers them with ESP-IDF Component Manager. MyBot's
[third-party notices](https://github.com/junlon2006/mybot-esp32s31/blob/81b34709d3a3fe2e1e9cbb0aef0e1c799326e1bb/THIRD_PARTY_NOTICES.md)
describe the separate RTSA terms and retained AOSL terms.

Build the ParcESP app with the pinned ESP-IDF for ESP32-S31. Check PSRAM
and AOSL task allocation settings against MyBot's ESP32-S31 defaults.
For live verification, configure the backend for Agora, then check the voice
chip, sustained two-way audio, leave/rejoin and speaker playback. The mock
backend supplies placeholder credentials, so it exercises the packing screen
with voice unavailable. The Buzz prompt is available in
[packing-agent-prompt.md](packing-agent-prompt.md) for Agent Studio.
