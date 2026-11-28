"""ParcESP dashboard: a read-only viewer of the backend's central database.

Reads backend/data/parc.db (SQLite, opened read-only) and the photo folder next to it,
and serves one page plus a small JSON API. Standard library only; it never writes.

    python3 dashboard/server.py                       # http://localhost:8100
    python3 dashboard/server.py --data backend/data --port 8100
"""
from __future__ import annotations

import argparse
import json
import mimetypes
import re
import sqlite3
from http import HTTPStatus
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

HERE = Path(__file__).resolve().parent
DEFAULT_DATA = HERE.parent / "backend" / "data"
SESSION_LIMIT = 500

# The checkpoints every packing task must pass, in workflow order (docs/parc/workflow.md).
# Each is satisfied by evidence stored in the database.
CHECKPOINTS = [
    ("label", "Label scanned"),
    ("inspection", "Inspection photo"),
    ("verified", "Inspection verified"),
    ("final_label", "Final label check"),
    ("recorded", "Recorded"),
]


class Store:
    """Read-only access to parc.db. One connection per request keeps it thread-safe."""

    def __init__(self, data_dir: Path) -> None:
        self.data_dir = data_dir.resolve()
        self.db_path = self.data_dir / "parc.db"

    def _connect(self) -> sqlite3.Connection:
        if not self.db_path.is_file():
            raise FileNotFoundError(f"database not found: {self.db_path}")
        conn = sqlite3.connect(f"file:{self.db_path}?mode=ro", uri=True)
        conn.row_factory = sqlite3.Row
        return conn

    @staticmethod
    def _checkpoints(session: dict, photos: list[dict], inspections: list[dict]) -> dict:
        stages = {p["stage"] for p in photos}
        last = inspections[-1] if inspections else None
        return {
            "label": "label" in stages,
            "inspection": "inspection" in stages,
            "verified": bool(last) and (last["verdict"] == "pass" or bool(last["overridden"])),
            "final_label": "final_label" in stages,
            "recorded": session["status"] == "completed",
        }

    def _session_rows(self, conn: sqlite3.Connection, where: str = "", args: tuple = ()) -> list[dict]:
        sessions = [dict(r) for r in conn.execute(
            f"SELECT * FROM packing_sessions {where} ORDER BY started_at DESC LIMIT ?",
            (*args, SESSION_LIMIT))]
        if not sessions:
            return []
        ids = tuple(s["id"] for s in sessions)
        marks = ",".join("?" * len(ids))
        photos, inspections, alerts = {}, {}, {}
        for r in conn.execute(f"SELECT id, session_id, stage, taken_at FROM photos "
                              f"WHERE session_id IN ({marks}) ORDER BY taken_at", ids):
            photos.setdefault(r["session_id"], []).append(dict(r))
        for r in conn.execute(f"SELECT * FROM inspections WHERE session_id IN ({marks}) "
                              f"ORDER BY attempt", ids):
            inspections.setdefault(r["session_id"], []).append(dict(r))
        for r in conn.execute(f"SELECT * FROM alerts WHERE session_id IN ({marks}) "
                              f"ORDER BY created_at", ids):
            alerts.setdefault(r["session_id"], []).append(dict(r))
        for s in sessions:
            s["photos"] = photos.get(s["id"], [])
            s["inspections"] = inspections.get(s["id"], [])
            s["alerts"] = alerts.get(s["id"], [])
            s["checkpoints"] = self._checkpoints(s, s["photos"], s["inspections"])
        return sessions

    # ---- API ----
    def overview(self) -> dict:
        with self._connect() as conn:
            sessions = self._session_rows(conn)
            blocked = [dict(r) for r in conn.execute(
                "SELECT a.*, (SELECT p.id FROM photos p WHERE p.session_id IS NULL "
                "  AND p.station_id = a.station_id AND p.stage = 'label' "
                "  AND p.taken_at <= a.created_at ORDER BY p.taken_at DESC LIMIT 1) AS photo_id "
                "FROM alerts a WHERE a.session_id IS NULL ORDER BY a.created_at DESC LIMIT 100")]
            orders = [dict(r) for r in conn.execute(
                "SELECT status, COUNT(*) AS n FROM orders GROUP BY status")]

        tasks, workers = [], {}
        for s in sessions:
            cp = s["checkpoints"]
            done = s["status"] == "completed"
            missing = [key for key, _ in CHECKPOINTS if not cp[key]]
            tasks.append({
                "id": s["id"], "station": s["station_id"], "order": s["order_id"],
                "packer": s["packer"] or "—", "status": s["status"], "stage": s["stage"],
                "startedAt": s["started_at"], "endedAt": s["ended_at"],
                "photos": len(s["photos"]), "attempts": len(s["inspections"]),
                "overridden": any(i["overridden"] for i in s["inspections"]),
                "alerts": len(s["alerts"]), "checkpoints": cp,
                # Only a completed task can be "missing" evidence; others are just unfinished.
                "complete": not missing, "flagged": done and bool(missing),
                "thumb": s["photos"][0]["id"] if s["photos"] else None,
            })
            w = workers.setdefault(s["packer"] or "—", {
                "packer": s["packer"] or "—", "tasks": 0, "completed": 0, "verified": 0,
                "flagged": 0, "aborted": 0, "overrides": 0, "photos": 0, "seconds": []})
            w["tasks"] += 1
            w["photos"] += len(s["photos"])
            w["overrides"] += tasks[-1]["overridden"]
            if s["status"] == "aborted":
                w["aborted"] += 1
            if done:
                w["completed"] += 1
                w["verified"] += not missing
                w["flagged"] += bool(missing)
                if s["ended_at"]:
                    w["seconds"].append(s["ended_at"] - s["started_at"])
        for w in workers.values():
            secs = w.pop("seconds")
            w["avgSeconds"] = round(sum(secs) / len(secs), 1) if secs else None

        completed = [t for t in tasks if t["status"] == "completed"]
        return {
            "dataDir": str(self.data_dir),
            "totals": {
                "tasks": len(tasks),
                "completed": len(completed),
                "inProgress": sum(t["status"] == "in_progress" for t in tasks),
                "aborted": sum(t["status"] == "aborted" for t in tasks),
                "verified": sum(t["complete"] for t in completed),
                "flagged": sum(t["flagged"] for t in tasks),
                "photos": sum(t["photos"] for t in tasks),
                "blocked": len(blocked),
            },
            "orders": {r["status"]: r["n"] for r in orders},
            "checkpoints": [{"key": k, "label": l} for k, l in CHECKPOINTS],
            "workers": sorted(workers.values(), key=lambda w: -w["tasks"]),
            "tasks": tasks,
            "blocked": [{"id": a["id"], "station": a["station_id"], "order": a["order_id"],
                         "code": a["code"], "message": a["message"], "at": a["created_at"],
                         "photo": a["photo_id"]} for a in blocked],
        }

    def task(self, session_id: int) -> dict | None:
        with self._connect() as conn:
            rows = self._session_rows(conn, "WHERE id = ?", (session_id,))
            if not rows:
                return None
            s = rows[0]
            lines = [dict(r) for r in conn.execute(
                "SELECT l.sku, l.qty, p.name, p.variant FROM order_lines l "
                "JOIN products p ON p.sku = l.sku WHERE l.order_id = ? ORDER BY l.position",
                (s["order_id"],))]

        log = [{"at": s["started_at"], "kind": "start",
                "text": f"Task started at station {s['station_id']} by {s['packer'] or 'unknown'}"}]
        for p in s["photos"]:
            log.append({"at": p["taken_at"], "kind": "photo", "stage": p["stage"],
                        "photo": p["id"], "text": f"Photo taken: {p['stage'].replace('_', ' ')}"})
        for i in s["inspections"]:
            result = json.loads(i["result_json"])
            log.append({"at": i["created_at"], "kind": "inspection", "verdict": i["verdict"],
                        "overridden": bool(i["overridden"]), "confidence": i["confidence"],
                        "lines": result.get("lines", []), "unexpected": result.get("unexpected", []),
                        "notes": result.get("notes"),
                        "text": f"Inspection #{i['attempt']}: {i['verdict']}"
                                + (" (supervisor override)" if i["overridden"] else "")})
        for a in s["alerts"]:
            log.append({"at": a["created_at"], "kind": "alert", "code": a["code"],
                        "text": a["message"]})
        if s["ended_at"]:
            log.append({"at": s["ended_at"], "kind": s["status"],
                        "text": f"Task {s['status']}" + (f" — {s['note']}" if s["note"] else "")})
        log.sort(key=lambda e: e["at"])
        return {
            "id": s["id"], "station": s["station_id"], "order": s["order_id"],
            "packer": s["packer"], "status": s["status"], "stage": s["stage"],
            "startedAt": s["started_at"], "endedAt": s["ended_at"], "note": s["note"],
            "checkpoints": s["checkpoints"], "lines": lines,
            "photos": [{"id": p["id"], "stage": p["stage"], "at": p["taken_at"]} for p in s["photos"]],
            "log": log,
        }

    def photo_file(self, photo_id: int) -> Path | None:
        with self._connect() as conn:
            row = conn.execute("SELECT path FROM photos WHERE id = ?", (photo_id,)).fetchone()
        if not row:
            return None
        path = (self.data_dir / row["path"]).resolve()
        # Never serve anything outside the data folder.
        if self.data_dir not in path.parents or not path.is_file():
            return None
        return path


def make_handler(store: Store) -> type[BaseHTTPRequestHandler]:
    class Handler(BaseHTTPRequestHandler):
        def log_message(self, *_: object) -> None:  # keep the console quiet
            pass

        def _send(self, status: int, body: bytes, ctype: str) -> None:
            self.send_response(status)
            self.send_header("Content-Type", ctype)
            self.send_header("Content-Length", str(len(body)))
            self.send_header("Cache-Control", "no-store")
            self.end_headers()
            self.wfile.write(body)

        def _json(self, value: object, status: int = 200) -> None:
            self._send(status, json.dumps(value).encode(), "application/json")

        def do_GET(self) -> None:  # noqa: N802
            path = self.path.split("?", 1)[0]
            try:
                if path in ("/", "/index.html"):
                    self._send(200, (HERE / "index.html").read_bytes(), "text/html; charset=utf-8")
                elif path == "/api/overview":
                    self._json(store.overview())
                elif m := re.fullmatch(r"/api/tasks/(\d+)", path):
                    task = store.task(int(m[1]))
                    self._json(task, 200) if task else self._json({"error": "not found"}, 404)
                elif m := re.fullmatch(r"/photos/(\d+)", path):
                    file = store.photo_file(int(m[1]))
                    if not file:
                        self._json({"error": "photo not found"}, 404)
                        return
                    ctype = mimetypes.guess_type(file.name)[0] or "image/jpeg"
                    self._send(200, file.read_bytes(), ctype)
                else:
                    self._json({"error": "not found"}, 404)
            except FileNotFoundError as exc:
                self._json({"error": str(exc)}, HTTPStatus.SERVICE_UNAVAILABLE)
            except sqlite3.Error as exc:
                self._json({"error": f"database error: {exc}"}, HTTPStatus.INTERNAL_SERVER_ERROR)

    return Handler


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--data", type=Path, default=DEFAULT_DATA,
                        help="backend data folder holding parc.db and photos/ (default: backend/data)")
    parser.add_argument("--host", default="0.0.0.0")
    parser.add_argument("--port", type=int, default=8100)
    args = parser.parse_args()
    store = Store(args.data)
    print(f"ParcESP dashboard on http://localhost:{args.port}  (reading {store.db_path})")
    ThreadingHTTPServer((args.host, args.port), make_handler(store)).serve_forever()


if __name__ == "__main__":
    main()
