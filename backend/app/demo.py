"""Demo reset: a clean, believable database for presenting ParcESP.

    POST /api/v1/admin/demo-reset

Wipes orders, parcels, photos and alerts, then:
  * fills today's history for other workers (Aina, Ben, Chen) by running the REAL
    workflow with mock vision on their own benches, so every record, photo and alert looks
    exactly like what a device produces, and spreads it over the past few hours;
  * leaves ONE real task: order DEMO_ORDER, open, with DEMO_PACKER set as the worker on the
    device station and the simulator station. That is the flow shown live.
Mock history never calls OpenAI or Agora.
"""
from __future__ import annotations

import io
import shutil
import time
from dataclasses import dataclass

import segno
from PIL import Image, ImageDraw

from .config import Settings
from .db import Database
from .demo_orders import DEMO_LABEL, DEMO_LINES
from .vision import MockVision
from .voice import MockVoice
from .workflow import Stage, Station, WorkflowError

DEMO_ORDER = DEMO_LABEL
DEMO_ORDER_LINES = DEMO_LINES
DEMO_PACKER = "Hanz"
DEMO_STATIONS = ("st1", "sim1")          # device default (Kconfig) and simulator default

# Mock orders for the history. All end up packed or cancelled, so DEMO_ORDER is the newest
# open order (the simulator's "valid label" picks the newest open order).
MOCK_ORDERS = [
    ("ORD-1101", "open", [("MUG-BLU", 2), ("NB-A5", 1)]),
    ("ORD-1102", "open", [("PEN-BLK", 3)]),
    ("ORD-1103", "open", [("MUG-RED", 1), ("MUG-BLU", 1)]),
    ("ORD-1104", "open", [("NB-A5", 2), ("PEN-BLK", 1)]),
    ("ORD-1105", "open", [("MUG-BLU", 1)]),
    ("ORD-1106", "open", [("NB-A5", 1), ("PEN-BLK", 2), ("MUG-RED", 1)]),
    ("ORD-1107", "open", [("PEN-BLK", 5)]),
    ("ORD-1108", "open", [("MUG-RED", 2)]),
    ("ORD-1109", "cancelled", [("NB-A5", 1)]),
    ("ORD-1110", "open", [("MUG-BLU", 1), ("NB-A5", 1)]),
]


@dataclass(frozen=True)
class Scene:
    """One mock parcel: who, where, what happens, and when (minutes ago, duration s)."""
    packer: str
    bench: str
    order: str
    minutes_ago: int
    duration_s: int
    inspection: str = "pass"          # "pass" | "fail" (fail -> override)
    wrong_final: str | None = None    # scan this label first at stage 4 (mismatch)
    abort: bool = False


SCENES = [
    Scene("Aina", "bench-2", "ORD-1101", 235, 96),
    Scene("Ben", "bench-3", "ORD-1102", 221, 74),
    Scene("Chen", "bench-4", "ORD-1103", 198, 131, inspection="fail"),
    Scene("Aina", "bench-2", "ORD-1104", 176, 88),
    Scene("Ben", "bench-3", "ORD-1109", 160, 5),                      # cancelled -> blocked
    Scene("Ben", "bench-3", "ORD-1105", 152, 69, wrong_final="ORD-1106"),
    Scene("Chen", "bench-4", "ORD-1106", 121, 117),
    Scene("Aina", "bench-2", "ORD-1101", 104, 4),                     # duplicate -> blocked
    Scene("Aina", "bench-2", "ORD-1107", 97, 92),
    Scene("Chen", "bench-4", "ORD-1108", 63, 81),
    Scene("Ben", "bench-3", "ORD-1110", 41, 58, abort=True),          # dropped at the bench...
    Scene("Ben", "bench-3", "ORD-1110", 33, 77),                      # ...and packed again
    Scene("Aina", "bench-2", "ORD-9999", 22, 4),                      # unknown -> blocked
]


def _label(order_id: str) -> bytes:
    png = io.BytesIO()
    segno.make(order_id, error="m").save(png, kind="png", scale=8, border=4)
    out = io.BytesIO()
    Image.open(io.BytesIO(png.getvalue())).convert("RGB").save(out, "JPEG", quality=85)
    return out.getvalue()


def _box(caption: str) -> bytes:
    img = Image.new("RGB", (480, 360), "#8a5a2b")
    draw = ImageDraw.Draw(img)
    draw.rectangle((24, 24, 456, 336), outline="#f1e3cf", width=6)
    draw.text((48, 170), caption, fill="#f1e3cf")
    out = io.BytesIO()
    img.save(out, "JPEG", quality=85)
    return out.getvalue()


def _play(scene: Scene, station: Station) -> None:
    station.set_packer(scene.packer)
    station.scan_label(_label(scene.order))
    if station.stage != Stage.PACKING:
        return                                  # blocked: recorded as an exception
    for _ in station.order.lines:
        station.next_item()
    if scene.abort:
        station.abort()
        return
    station.inspect([_box(f"{scene.order} parcel")])
    if station.stage == Stage.INSPECTION:
        station.override("__demo__")            # supervisor override (PIN set below)
    if scene.wrong_final:
        station.scan_label(_label(scene.wrong_final))
    station.scan_label(_label(scene.order))


def reset_demo(db: Database, settings: Settings) -> dict:
    """Rebuild the demo database. Caller must drop in-memory stations afterwards."""
    db.load_seed(settings.seed_file)
    shutil.rmtree(settings.data_dir / "photos", ignore_errors=True)
    (settings.data_dir / "photos").mkdir(parents=True, exist_ok=True)
    for order_id, status, lines in MOCK_ORDERS:
        db.add_order(order_id, lines, status)
    db.add_order(DEMO_ORDER, DEMO_ORDER_LINES)
    # Starter orders from seed/demo.json would compete with the demo order: drop them.
    db.delete_unused_orders(["ORD-1001", "ORD-1002", "ORD-1003", "ORD-1004"])

    now = time.time()
    benches: dict[tuple[str, str], Station] = {}
    for scene in SCENES:
        mock = settings.model_copy(update={"mock_inspection": scene.inspection,
                                           "supervisor_pin": "__demo__"})
        key = (scene.bench, scene.inspection)
        if key not in benches:
            benches[key] = Station(scene.bench, db, MockVision(mock), MockVoice(), mock)
        station = benches[key]
        mark = db.last_ids()
        try:
            _play(scene, station)
        except WorkflowError:
            pass
        start = now - scene.minutes_ago * 60
        db.retime_since(mark, start, start + scene.duration_s)

    for station_id in DEMO_STATIONS:
        db.set_station_packer(station_id, DEMO_PACKER)
    return {"demo_order": DEMO_ORDER, "packer": DEMO_PACKER, "stations": list(DEMO_STATIONS),
            "mock_parcels": len(SCENES)}
