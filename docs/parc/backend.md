# Backend guide

**You own:** `backend/` (Python FastAPI server), and on the device `app_backend/` (client
for the server), `app_session/` (glue between the three parts), `main/`, `app_display/`,
`app_config/`, `sdkconfig*`, `partitions.csv`.
**Your contract:** [interfaces.md § HTTP API](interfaces.md#http-api-backend) and
`app_backend.h`.

## What the backend does

1. Make an Agora RTC token for the device (needs the App Certificate).
2. Start an Agora Conversational AI agent in that channel (REST API, customer ID/secret,
   with your LLM / TTS / ASR settings) and stop it later.
3. Return `{session_id, app_id, channel, token, uid}` to the device.

No audio passes through the backend.

## Loop

```sh
cd backend
.venv/bin/uvicorn app.main:app --host 0.0.0.0 --port 8000 --reload
curl -X POST localhost:8000/api/v1/sessions -H 'content-type: application/json' -d '{"device_id":"x"}'
.venv/bin/python -m pytest -q
```

`PARC_MODE=mock` (default) returns fake sessions; `PARC_MODE=agora` uses
`AgoraProvider` in `app/providers.py` (to be written). Secrets go in `backend/.env`
(git-ignored), never in git.

## Tasks

1. Implement `AgoraProvider.start/stop` from Agora's current Conversational AI docs.
2. Implement `app_backend.c` on the device with `esp_http_client` + JSON
   (`espressif/cjson`), 10 s timeout, using the same JSON as the mock.
3. Device Wi-Fi: bring it up in `main` from `app_config_load_wifi()` (credentials are set
   in Vibe Mode) before `app_session_create()`.
4. Replace the `PARC_BACKEND_BASE_URL` / `PARC_DEVICE_ID` `#define`s in `main/main.c`
   (Kconfig or NVS).
5. Join the parts step by step ([workflow.md](workflow.md#joining-the-parts)).
   `app_session` already runs the whole flow against the stubs; see its
   [README](../../projects/parc/components/app_session/README.md).
6. Known issue: full `idf.py build` fails the bootloader size check (0x6120 > 0x6000),
   inherited from the template; `idf.py app` and `iris system-update` are what we use.

Demo install (anyone with the board): `python mosaico.py iris system-update --project projects/parc`
(`recover` first only for a blank board); see
[.agents/skills/mosaico-device-operations](../../.agents/skills/mosaico-device-operations/SKILL.md).

## Option: no laptop (backend logic on the device)

`app_backend.h` stays the same, so this is a change inside your part only:
`app_backend.c` calls Agora's REST API directly instead of our server.

| | Laptop backend (default) | On the device |
| --- | --- | --- |
| Secrets | Stay on the laptop | Compiled into firmware — fine for a private demo, **never publish it as an Idea**; rotate keys after |
| Speed to build | Fast (Python, hot reload) | Slower (C, HTTPS, flash each change) |
| Tokens | Generated with Agora's library | Easiest with an App ID in testing mode (no certificate/token) |
| Demo day | Laptop must be on the same network | Board alone on Wi-Fi |

Suggested path: build it on the laptop first, move it on-device only if the demo needs
to stand alone.
