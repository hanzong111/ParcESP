# ParcESP backend

Runs on a laptop or server, **not** on the device. Hands the Mosaico what it needs to join
an Agora voice channel and starts/stops the Agora AI agent. Holds all secrets.

```sh
python3 -m venv .venv
.venv/bin/pip install -r requirements.txt
cp .env.example .env          # PARC_MODE=mock needs no Agora account
.venv/bin/uvicorn app.main:app --host 0.0.0.0 --port 8000 --reload
.venv/bin/python -m pytest -q
```

| File | Purpose |
| --- | --- |
| `app/main.py` | HTTP API (contract: `docs/parc/interfaces.md`) |
| `app/providers.py` | `MockProvider` (works) and `AgoraProvider` (TODO) |
| `app/config.py` | Settings from `.env` |
| `tests/` | Contract tests for the device-facing API |

Guide: [docs/parc/backend.md](../docs/parc/backend.md).
