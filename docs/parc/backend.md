# Backend guide

**You own:** `backend/` (Python FastAPI server), and on the device `app_backend/` (client
for the server), `app_session/` (glue between the parts), `app_wifi/`, `main/`,
`app_display/`, `app_config/`, `sdkconfig*`, `partitions.csv`.
**Your contract:** [interfaces.md § HTTP API](interfaces.md#http-api-backend) (device),
[§ Web station API](interfaces.md#web-station-api-frontend-nextjs--camelcase) (web).

## What the backend does

It runs the five packing stages for every station and is the single source of truth
([architecture.md](architecture.md#the-five-stages)):

| Module | Job |
| --- | --- |
| `app/workflow.py` | The per-station state machine (stages 1–5). Screen taps, web buttons and voice tool calls all call the same methods |
| `app/vision.py` | Label QR/barcode decoding (zxing-cpp), GPT-luna fallback for unreadable labels, GPT-luna box inspection. The pass/fail rule is ours, not the model's: counts must match, nothing unexpected, confidence ≥ threshold |
| `app/voice.py` | Agora Conversational AI agent per station (managed LLM/ASR/TTS): keeps the agent's context on the current step, speaks announcements, serves its tools (`next_step` etc.). Runs on a background queue; failures never block packing |
| `app/db.py` | SQLite + photo folder in `backend/data/` (git-ignored): products, orders, sessions, photos, inspections, alerts |
| `app/web.py` | camelCase API, state WebSocket, history, dashboard for the Next.js web station |
| `app/main.py` | Device API, agent tools, demo helpers, `/report` page |
| `seed/demo.json` | Demo products and orders (loaded into an empty database) |

## Run it

```sh
cd backend
python3 -m venv .venv && .venv/bin/pip install -r requirements.txt
cp .env.example .env          # all mock by default: no accounts needed
.venv/bin/uvicorn app.main:app --host 0.0.0.0 --port 8000 --reload
.venv/bin/python -m pytest -q # (machines with ROS: prefix with `env -u PYTHONPATH`)
```

Open `http://localhost:8000/docs` (try every endpoint) and `http://localhost:8000/report`.

## Try the whole flow from a laptop (no device)

```sh
curl -o label.png localhost:8000/api/v1/orders/ORD-1001/label.png          # printable label
curl -F photo=@label.png localhost:8000/api/v1/stations/st1/label         # stage 1
curl -X POST localhost:8000/api/v1/stations/st1/next                      # stage 2
curl -F photos=@box.jpg localhost:8000/api/v1/stations/st1/inspect        # stage 3 (any JPEG in mock)
curl -F photo=@label.png localhost:8000/api/v1/stations/st1/label         # stages 4 + 5
```

Demo data: `ORD-1001`, `ORD-1002`, `ORD-1004` open; `ORD-1003` cancelled. Reset with
`POST /api/v1/admin/seed`. Upload real product photos (used by inspection and shown on
screens) with `PUT /api/v1/admin/products/{sku}/image`.

## Modes (`backend/.env`)

| Setting | Mock (default) | Real |
| --- | --- | --- |
| `VISION_MODE` | Labels still decode for real; inspection answers `MOCK_INSPECTION=pass\|fail` | `openai` + `OPENAI_API_KEY`, `VISION_MODEL=gpt-luna` (check the exact model ID) |
| `VOICE_MODE` | Logs what the agent would say | `agora` + `AGORA_APP_ID`, `AGORA_CUSTOMER_ID/SECRET`, `PUBLIC_BASE_URL` |

### Drive the real backend from the device simulator (live mode)

```sh
.venv/bin/uvicorn app.main:app --host 0.0.0.0 --port 8010        # in backend/
PARC_BACKEND_URL=http://127.0.0.1:8010 PARC_STATION_ID=sim1 \
  python mosaico.py project sim --project projects/parc --interactive   # repo root
```

The screen then talks HTTP to the backend (same parser and state mapping as the
device). There is no camera on a PC: the amber **SIM** sheet picks which label the
"camera" sees (valid / unreadable / unknown / cancelled / duplicate; at stage 4 match /
mismatch), fetched from the backend's QR generator. Inspection sends
`PARC_SIM_BOX_PHOTO` (a JPEG path) or a grey photo; the verdict comes from the backend
(`MOCK_INSPECTION`, or GPT-luna). Without `PARC_BACKEND_URL` the simulator uses its
built-in fake backend. Needs `libcurl4-openssl-dev`.

### Turn on real image recognition (OpenAI)

1. `cp backend/.env.example backend/.env` (once). `.env` is git-ignored: never commit it.
2. In `backend/.env` set:
   ```
   VISION_MODE=openai
   OPENAI_API_KEY=sk-...your key...
   VISION_MODEL=gpt-luna        # the exact model ID from your OpenAI dashboard
   ```
3. Check it: `cd backend && .venv/bin/python -m scripts.check_openai` (key, model, one
   label read). Add `box.jpg --order ORD-1001` to also inspect a real photo.
4. Restart uvicorn (`--reload` does not pick up `.env` changes).
5. Upload a reference photo per product (`PUT /api/v1/admin/products/{sku}/image`): the
   model compares the box against them, which makes counting much more reliable.

Tuning: `MIN_INSPECTION_CONFIDENCE` (default 0.6). The model only reports counts;
pass/fail is decided in `app/vision.py:apply_rules`.

For voice tools, Agora's cloud must reach the laptop: run a tunnel, e.g.
`cloudflared tunnel --url http://localhost:8000`, and put its HTTPS URL in `PUBLIC_BASE_URL`.

## Not done yet / to verify

1. **Agora live test.** Agent start, context update, speak and leave were run against a
   live account on 2026-11-28 (managed `openai` gpt-4.1-mini, `ares` ASR, managed MiniMax
   `speech-2.6-turbo` TTS). Tool calls through the tunnel are not yet confirmed by a
   spoken test: try "next" on `/voice-test`.
2. **RTC tokens.** With `AGORA_APP_CERTIFICATE` set, `app/agora_token.py` builds
   AccessToken2 tokens for the device and the agent (24 h).
3. **GPT-luna live test** of inspection prompts with real product photos.
4. **Device side is wired** (`app_backend`, `app_session`, `app_wifi`): it polls `/state`,
   posts photos and actions, and joins voice from `/voice`. Not yet run on a board.
   `app_camera` is still a stub (owner to agree with frontend).
5. In-progress parcels live in memory: restarting the backend drops them (records stay).
6. Known firmware issue: full `idf.py build` fails the bootloader size check
   (0x6120 > 0x6000), from the template; `idf.py app` and `iris system-update` work.
7. Set the laptop IP and station: `idf.py -C projects/parc menuconfig` → **ParcESP**
   (`CONFIG_PARC_BACKEND_URL`, `CONFIG_PARC_STATION_ID`). Wi-Fi credentials come from Vibe Mode.
8. Device JSON parsing has a host test: `projects/parc/components/app_backend/test/host/run.sh`.

Demo install (anyone with the board): `python mosaico.py iris system-update --project projects/parc`
(`recover` first only for a blank board); see
[.agents/skills/mosaico-device-operations](../../.agents/skills/mosaico-device-operations/SKILL.md).
