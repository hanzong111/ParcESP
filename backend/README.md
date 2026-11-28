# ParcESP backend

Runs on a laptop, **not** on the device. Owns the 5-stage packing workflow for every
station, does vision with GPT-luna, drives the Agora voice agent, and stores everything in
SQLite + a photo folder. Holds all secrets.

```sh
python3 -m venv .venv
.venv/bin/pip install -r requirements.txt
cp .env.example .env          # mock mode: no accounts needed
.venv/bin/uvicorn app.main:app --host 0.0.0.0 --port 8000 --reload
.venv/bin/python -m pytest -q
```

- API docs: http://localhost:8000/docs · Report: http://localhost:8000/report
- Contracts: [docs/parc/interfaces.md](../docs/parc/interfaces.md)
- Guide (modules, modes, curl walkthrough, open items): [docs/parc/backend.md](../docs/parc/backend.md)
