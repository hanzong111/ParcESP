"""Fill dashboard/demo-data with realistic records by driving the real backend in mock mode.

Uses the backend's own app (no device, no accounts), so the database and photos look
exactly like what the ESP produces. Run with the backend's venv:

    backend/.venv/bin/python dashboard/demo_data.py
    python3 dashboard/server.py --data dashboard/demo-data
"""
from __future__ import annotations

import io
import shutil
import sqlite3
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / "backend"))

import segno  # noqa: E402
from fastapi.testclient import TestClient  # noqa: E402
from PIL import Image, ImageDraw  # noqa: E402

from app.config import Settings  # noqa: E402
from app.main import create_app  # noqa: E402
from app.voice import MockVoice, QueuedVoice  # noqa: E402

OUT = HERE / "demo-data"


def label(order_id: str) -> bytes:
    png = io.BytesIO()
    segno.make(order_id, error="m").save(png, kind="png", scale=8, border=4)
    out = io.BytesIO()
    Image.open(io.BytesIO(png.getvalue())).convert("RGB").save(out, "JPEG", quality=85)
    return out.getvalue()


def box(caption: str, color: str) -> bytes:
    img = Image.new("RGB", (320, 320), color)
    draw = ImageDraw.Draw(img)
    draw.rectangle((30, 30, 290, 290), outline="white", width=6)
    draw.text((50, 150), caption, fill="white")
    out = io.BytesIO()
    img.save(out, "JPEG", quality=85)
    return out.getvalue()


def client_for(mock_inspection: str) -> TestClient:
    settings = Settings(_env_file=None, data_dir=OUT, mock_inspection=mock_inspection)
    return TestClient(create_app(settings, voice=QueuedVoice(MockVoice())))


def run(c: TestClient, station: str, packer: str, order: str, *, finish=True, override=False,
        wrong_final: str | None = None) -> None:
    s = f"/api/v1/stations/{station}"
    c.post(f"{s}/packer", json={"name": packer})
    state = c.post(f"{s}/label", files={"photo": ("l.jpg", label(order), "image/jpeg")}).json()
    if state["stage"] != "packing":
        return  # blocked (cancelled / duplicate / unknown): recorded as an exception
    for _ in state["lines"]:
        c.post(f"{s}/next")
    if not finish:
        return
    photos = [("photos", (f"p{i}.jpg", box(f"{order} view {i + 1}", col), "image/jpeg"))
              for i, col in enumerate(["#8a5a2b", "#6b4423"])]
    state = c.post(f"{s}/inspect", files=photos).json()
    if state["stage"] == "inspection" and override:
        c.post(f"{s}/override", json={"pin": "0000"})
    if wrong_final:
        c.post(f"{s}/label", files={"photo": ("f.jpg", label(wrong_final), "image/jpeg")})
    c.post(f"{s}/label", files={"photo": ("f.jpg", label(order), "image/jpeg")})


def main() -> None:
    shutil.rmtree(OUT, ignore_errors=True)
    passing = client_for("pass")
    with sqlite3.connect(OUT / "parc.db") as db:  # two extra open orders for this demo
        for order_id, sku, qty in [("ORD-1005", "NB-A5", 2), ("ORD-1006", "PEN-BLK", 4)]:
            db.execute("INSERT INTO orders VALUES (?, 'open')", (order_id,))
            db.execute("INSERT INTO order_lines VALUES (?, 0, ?, ?)", (order_id, sku, qty))
    run(passing, "st1", "Aina", "ORD-1001")
    run(passing, "st2", "Ben", "ORD-1003")                         # cancelled -> blocked
    run(passing, "st1", "Aina", "ORD-1001")                        # duplicate -> blocked
    run(passing, "st2", "Ben", "ORD-1004", wrong_final="ORD-1002")  # mismatch, then fixed

    failing = client_for("fail")                                   # same data dir
    run(failing, "st3", "Chen", "ORD-1002", override=True)          # failed, supervisor override
    run(failing, "st1", "Aina", "ORD-9999")                        # unknown order -> blocked

    # Demo of the "missing checkpoint" flag: a task recorded without its final label photo
    # (what the dashboard should catch if a device ever skips a step).
    with sqlite3.connect(OUT / "parc.db") as db:
        sid = db.execute("SELECT id FROM packing_sessions WHERE order_id = 'ORD-1004'").fetchone()[0]
        db.execute("UPDATE photos SET session_id = NULL WHERE session_id = ? AND stage = 'final_label'",
                   (sid,))
        db.execute("UPDATE packing_sessions SET note = 'demo: final label photo removed' WHERE id = ?",
                   (sid,))

    # One task aborted at the station, one still being packed.
    run(passing, "st2", "Ben", "ORD-1005", finish=False)
    passing.post("/api/v1/stations/st2/abort")
    run(passing, "st3", "Chen", "ORD-1006", finish=False)
    print(f"demo data written to {OUT}")


if __name__ == "__main__":
    main()
