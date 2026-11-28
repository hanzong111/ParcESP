# ParcESP — Claude instructions

ParcESP is a **hackathon** project: one ESP-Mosaico Idea (a voice-guided packing-station
assistant on the Mosaico: label scan → guided packing → vision inspection → final check → record) built by three people in parallel. Speed matters: keep checks and process light.

The upstream ESP-Mosaico workspace rules still apply (pinned ESP-IDF, esp32s31 target,
device operations only through `python mosaico.py`):

@AGENTS.md

## First thing in every new session

Before doing any other work, ask the user which part they are working on, with the
AskUserQuestion tool, options:

- **Frontend** — the device screen (GSP scene + `app_ui`, tested in the simulator) and
  the Next.js web station in `frontend/`
- **Agora voice** — live voice on the device (`app_agora`: mic, speaker, Agora RTC)
- **Backend** — the server in `backend/`, the device client `app_backend`, and the
  device glue (`main`, `app_session`, Wi-Fi, config)

Then read `docs/parc/<part>.md` (frontend, agora or backend) and work only in
that part's directories. Skip the question only if the user already said which part.

## Architecture (details: docs/parc/architecture.md)

```
Mosaico device (projects/parc/)                      Laptop / cloud
  app_ui (FRONTEND) <-> app_session (BACKEND) <-> app_agora (AGORA) ==audio==> Agora cloud AI agent
                              |                                                        ^
                        app_backend (BACKEND client) --HTTP start/stop--> backend/ (BACKEND) --REST--+
```

| Part | Owns | Quick check before merging |
| --- | --- | --- |
| Frontend | `projects/parc/components/app_ui/`, `frontend/` | `python mosaico.py project sim --project projects/parc --interactive` |
| Agora | `projects/parc/components/app_agora/` | `idf.py -C projects/parc app` |
| Backend | `backend/`, `projects/parc/components/{app_backend,app_session,app_wifi,app_display,app_config}/`, `projects/parc/main/`, `sdkconfig*`, `partitions.csv` | `cd backend && .venv/bin/python -m pytest -q` and `idf.py -C projects/parc app` |

- Parts touch only through the contracts in `docs/parc/interfaces.md`: `app_ui.h`,
  `app_agora.h`, `app_backend.h` and the backend HTTP API. If you change one, update
  `interfaces.md` in the same commit and tell the user to post it to the team.
- `app_agora.c` and `app_camera.c` are **stubs** that already satisfy their contracts, so
  the firmware builds and the full flow runs today. `app_camera` has no owner yet.
- Don't edit another part's directory; if you need a change there, tell the user what to
  ask that part's owner for.
- Secrets (Agora certificate/keys, LLM keys) go in `backend/.env` only, never in git.

## Environment

- `. ~/esp/esp-idf/export.sh` in each shell (ESP-IDF `7b9cc1ac79f8`, target esp32s31).
- First time: `idf.py -C projects/parc -D IDF_TARGET=esp32s31 reconfigure`.
- Use `idf.py -C projects/parc app` to build: full `idf.py build` currently fails the
  bootloader size check (template issue, tracked in docs/parc/backend.md).
- Backend tests on machines with ROS: `env -u PYTHONPATH .venv/bin/python -m pytest -q`.

`docs/parc/` is shared by everyone. Docs index: `docs/parc/README.md`. Keep those docs updated when you change behaviour
or contracts.
