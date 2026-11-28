# Working in parallel (hackathon mode)

Speed first. Keep it simple:

- Work on a branch named after your part: `frontend`, `agora`, `backend` (or `frontend/<topic>` if you like). Merge into `main` often.
- Stay inside your part's directories ([architecture.md](architecture.md#parts-and-ownership)).
  Then merges almost never conflict.
- Changing a contract (`include/app_*.h` or the HTTP API)? Update
  [interfaces.md](interfaces.md) in the same commit and post it in the group chat.
- Same laptop, several people? `git worktree add ../ParcESP-<part> <branch>`.

## One quick check before merging

| Part | Check |
| --- | --- |
| Frontend | Simulator opens and your screens work: `python mosaico.py project sim --project projects/parc --interactive` |
| Agora | Firmware builds: `idf.py -C projects/parc app` |
| Backend | `cd backend && .venv/bin/python -m pytest -q`, plus `idf.py -C projects/parc app` if you touched device code |

## Joining the parts

| Step | Goal | Who |
| --- | --- | --- |
| 0 | Skeleton builds, sim runs, backend mock works (**done**) | — |
| 1 | Each part works alone (UI designed in sim; Agora joins a channel with a console token; backend starts a real agent) | each part |
| 2 | Device on Wi-Fi gets a real session from the backend | backend |
| 3 | Full voice loop on the device | agora + backend |
| 4 | Polish on the real screen, demo install via `python mosaico.py iris system-update` | everyone |

Blocked by another part? Keep using its stub and move on.
