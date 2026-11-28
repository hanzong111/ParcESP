# ParcESP dashboard

A read-only viewer of the backend's central database (`backend/data/parc.db` plus its
photo folder), so the team can check what the ESP stations sent back. It is a
separate solo part: it never writes and does not change any contract.

```sh
python3 dashboard/server.py                         # http://localhost:8100, reads backend/data
python3 dashboard/server.py --data /path/to/data    # another data folder
```

Standard library only, no install. Refreshes every 5 seconds.

## What it shows

- **Totals**: tasks, completed, in progress, share of completed tasks that are fully
  verified, tasks missing a checkpoint, photos saved, blocked scans.
- **Workers**: per packer, how many completed tasks carry every checkpoint, how many are
  flagged, supervisor overrides and average packing time.
- **Blocked scans**: label scans that never opened a task (cancelled, duplicate,
  unknown or unreadable order), with the label photo.
- **Tasks**: one row per packing session with five checkpoint dots. Click a row to open
  its photos and a time-ordered log (photos, inspection verdicts with counts, alerts,
  overrides, end of task).

## Checkpoints

Each task must have evidence for all five, taken from the database:

| Checkpoint | Evidence |
| --- | --- |
| Label scanned | a `label` photo on the session |
| Inspection photo | at least one `inspection` photo |
| Inspection verified | last inspection is `pass`, or a failed one was overridden |
| Final label check | a `final_label` photo |
| Recorded | session status `completed` |

A completed task missing any of these is flagged red. In-progress and aborted tasks
just show the checkpoints they have reached.

## Demo data

```sh
env -u PYTHONPATH backend/.venv/bin/python dashboard/demo_data.py
python3 dashboard/server.py --data dashboard/demo-data
```

`demo_data.py` drives the real backend in mock mode into `dashboard/demo-data/`
(git-ignored): passed, overridden, mismatched, cancelled, duplicate, unknown, aborted
and in-progress tasks. One task has its final label photo removed on purpose to show
the missing-checkpoint flag.
