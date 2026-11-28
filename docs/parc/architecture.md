# ParcESP architecture

ParcESP is one ESP-Mosaico Idea: a voice assistant on the Mosaico. You press a control on
the screen, talk, and an AI agent answers out loud. Three people build three parts
in parallel; a small glue component (`app_session`, owned by backend) joins them.

## Where things run

```
┌──────────────── Mosaico (ESP32-S31) ─────────────────┐
│  app_ui        app_session        app_agora          │
│ (FRONTEND) ◀──▶ (BACKEND glue)◀──▶ (AGORA)            │
│                     │                 │ live audio   │
│               app_backend (BACKEND,   │ (RTC)        │
│               device-side client)     │              │
└─────────────────────┼─────────────────┼──────────────┘
                      │ HTTP (start/stop)│
                      ▼                  ▼
          backend/ on a laptop     Agora cloud (SD-RTN)
          or server (BACKEND)  ──▶ Conversational AI agent:
          holds all secrets,        speech-to-text → LLM → text-to-speech
          creates tokens,           joins the same channel as the device
          starts/stops the agent
```

- **Everything under `projects/parc/` runs on the device** and is installed as one firmware.
- **`backend/` never runs on the device.** It holds secrets (Agora App Certificate,
  customer key/secret, LLM keys) that must not be shipped in firmware.
- **Audio never goes through HTTP or the laptop.** The device streams mic audio to Agora's
  cloud and plays the agent's voice from it. The backend only sends control messages.

## One conversation, step by step

1. User presses talk → `app_ui` emits `APP_UI_ACTION_TALK_START`.
2. `app_session` shows `CONNECTING` and calls `app_backend_start_session()`.
3. `app_backend` → `POST /api/v1/sessions` on the backend.
4. Backend creates an RTC token, starts an Agora AI agent in a new channel, and returns
   `{session_id, app_id, channel, token, uid}`.
5. `app_session` calls `app_agora_join()` with those values.
6. Agora reports `JOINED` → UI shows `LISTENING`. While the agent talks, `SPEAKING`.
7. User presses stop → `app_agora_leave()` → `DELETE /api/v1/sessions/{id}` → UI `IDLE`.
8. Any failure → UI `ERROR` + a short message; resources are released.

## Parts and ownership

| Part | Directories it owns | Runs on | Test without the others |
| --- | --- | --- | --- |
| **Frontend** | `projects/parc/components/app_ui/` (scene, fonts, controller, `host/` sim adapter) | Device | GSP simulator on a PC; `host/platform_pc.c` fakes the session |
| **Agora** | `projects/parc/components/app_agora/` | Device | Feed it join params from the backend in mock/real mode; stub UI is fine |
| **Backend** | `backend/` (server); on the device `app_backend/` (HTTP client), `app_session/` (glue), `main/`, `app_display/`, `app_config/`, `sdkconfig*`, `partitions.csv` | Laptop/server + device | `pytest`; `curl`; mock mode needs no Agora account; glue runs against the stubs today |

## Why it parallelises

- Parts talk only through the **contracts** in [interfaces.md](interfaces.md): three C
  headers and one HTTP API. No part includes another part's private files.
- Every part ships a **stub** that already satisfies its contract, so the whole firmware
  builds and the full flow runs from day one. Each person replaces only their own stub.
- Only `app_session` knows about more than one part; that is where joining happens.

## Dependency rules (enforced by CMake `REQUIRES`)

```
main ─▶ app_session ─▶ app_ui ─▶ esp-gsp
               ├─────▶ app_backend ─▶ app_agora (header only, for join params)
               └─────▶ app_agora
main ─▶ app_display, app_config  (template, platform)
```

`app_ui` must never depend on `app_agora`, `app_backend` or `app_session`. `app_agora`
must never depend on `app_backend` or `app_ui`.

## Platform rules that still apply

The upstream workspace rules in [AGENTS.md](../../AGENTS.md) and
[projects/AGENTS.md](../../projects/AGENTS.md) apply to everyone: pinned ESP-IDF
`7b9cc1a`, target `esp32s31`, device operations only through `python mosaico.py`,
and the Vibe Mode partition contract.
