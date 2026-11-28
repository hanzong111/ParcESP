# ParcESP architecture

ParcESP is one ESP-Mosaico Idea: a **packing-station assistant**. The Mosaico (camera,
screen, mic, speaker) checks every parcel in five stages, guided by an Agora voice agent,
and records the result centrally. Three people build three parts in parallel.

## The five stages

| Stage | What the worker does | What the system does |
| --- | --- | --- |
| 1. Identify the order | Photographs the shipping label | Backend decodes the QR (vision AI reads the text as fallback), loads the order, blocks cancelled / duplicate / unknown orders |
| 2. AI-guided packing | Packs, taps or says "next" | Agora agent speaks each item, variant and quantity; screen shows the same checklist with the product picture |
| 3. AI vision inspection | Taps "Inspect", photographs the open box (1–3 photos) | Vision AI (GPT-luna) counts what it sees vs the order. Fail → fix and retry, or supervisor PIN override |
| 4. Final parcel check | Seals the box, photographs the label again | Label must match the inspected order; re-checks cancelled / duplicate |
| 5. Record and report | — | Saves result, photos, timestamps and status in SQLite; visible on the web report |

## Where things run

```
┌──────────────── Mosaico (ESP32-S31) ───────────────────┐
│ app_ui (FRONTEND)  ◀──▶ app_session (BACKEND glue) ◀──▶ app_agora (AGORA)
│ screen + camera         polls state, posts photos       mic/speaker, RTC
└──────────────────────────────┼──────────────────────────────┼──────────┘
              HTTP on local Wi-Fi                     live audio (RTC)
                               ▼                              ▼
        backend/ on a laptop (BACKEND)            Agora cloud: voice agent
        - packing workflow (source of truth)      (managed gpt-4.1-mini, ASR, TTS)
        - SQLite + photo folder, web report  ◀──  calls tools next/repeat/status
        - GPT-luna vision (labels, inspection)    via a public tunnel
        - tells the agent what to say  ─────────▶ /update, /speak
```

- **The backend owns all packing state.** The device only displays the state it polls
  and sends photos and taps. Voice tool calls and screen taps go through the same
  backend functions, so screen and voice cannot disagree.
- **Voice is fully Agora** (managed LLM/ASR/TTS). **Vision is GPT-luna** called from the
  backend, because Agora has no backend image-analysis API.
- **Voice is off the critical path:** if Agora is down, packing still works by screen.
- **Audio never goes through the laptop.** Device ↔ Agora cloud directly.
- **Web station** (`frontend/`, Next.js, laptop/tablet browser at the bench) is a second
  view of the same station state: live state over a WebSocket, history, dashboard. It
  calls the same actions as the device and holds no packing rules or secrets.

## Parts and ownership

| Part | Directories it owns | Runs on | Test without the others |
| --- | --- | --- | --- |
| **Frontend** | `projects/parc/components/app_ui/` (device screen: scene, fonts, controller, `host/` sim adapter) and `frontend/` (Next.js web station) | Device + browser | GSP simulator; web station against the backend in mock mode |
| **Agora** | `projects/parc/components/app_agora/` | Device | Feed it join params from the backend in mock/real mode; stub UI is fine |
| **Backend** | `backend/` (server); on the device `app_backend/` (HTTP client), `app_session/` (glue), `app_wifi/`, `main/`, `app_display/`, `app_config/`, `sdkconfig*`, `partitions.csv` | Laptop/server + device | `pytest`; `curl`; mock mode needs no Agora account; glue runs against the stubs today |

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

## Device components

```
main ─▶ app_wifi ─▶ app_config            (Wi-Fi from Vibe Mode credentials)
main ─▶ app_session ─▶ app_ui ─▶ esp-gsp  (screen)
              ├─────▶ app_backend ─▶ cJSON, esp_http_client
              ├─────▶ app_camera           (owner TBD; stub returns a test label)
              └─────▶ app_agora            (voice; stub until the SDK is in)
```

`app_session` runs one worker task: it polls the backend every second (3 s while
offline), turns UI actions into camera photos and backend calls, pushes every state
change to `app_ui_show()`, and keeps the station's Agora channel joined.
