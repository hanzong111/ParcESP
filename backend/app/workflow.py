"""The packing workflow: one state machine per station, stages 1-5.

    scan_label --(valid label)--> packing --(inspect)--> inspection
        ^                                                   |  fail: fix + re-inspect,
        |                                                   |        or supervisor override
        +--(label matches: record, stage 5)-- final_scan <--+ pass

The backend is the single source of truth. Every change bumps `version`, so the device
can poll GET /state cheaply and redraw only when it changes. Screen actions and voice
tool calls go through the same methods, so screen and voice can never disagree.
"""
from __future__ import annotations

import json
import threading
import time
from dataclasses import dataclass
from enum import Enum

from .config import Settings
from .db import Database, Order
from .demo_orders import DEMO_LABEL, is_demo_order, order_for_demo_scan
from .vision import InspectionResult, LineCheck, VisionClient
from .voice import VoiceAgent

MAX_PHOTO_BYTES = 2 * 1024 * 1024
MAX_INSPECTION_PHOTOS = 3


class Stage(str, Enum):
    SCAN_LABEL = "scan_label"      # stage 1 (and idle between parcels)
    PACKING = "packing"            # stage 2
    INSPECTION = "inspection"      # stage 3 (after a failed attempt)
    FINAL_SCAN = "final_scan"      # stage 4; stage 5 happens on success


class WorkflowError(Exception):
    """Action not allowed now (HTTP 409) or bad input (HTTP 400/413)."""

    def __init__(self, status: int, code: str, message: str) -> None:
        super().__init__(message)
        self.status, self.code, self.message = status, code, message


@dataclass
class Alert:
    code: str      # unreadable_label | unknown_order | cancelled | duplicate | mismatch |
                   # inspection_failed | wrong_pin | vision_error
    message: str
    order_id: str | None = None


def item_sentence(order: Order, index: int) -> str:
    line = order.lines[index]
    variant = f", {line.product.variant}" if line.product.variant else ""
    return (f"Item {index + 1} of {len(order.lines)}: pack {line.qty} "
            f"{line.product.name}{variant}.")


def order_summary(order: Order) -> str:
    items = "\n".join(f"{i + 1}. {l.qty} x {l.product.name} ({l.product.variant}) [sku {l.sku}]"
                      for i, l in enumerate(order.lines))
    return f"Current order {order.id} has {len(order.lines)} items:\n{items}"


def inspection_sentence(result: InspectionResult, order: Order) -> str:
    names = {l.sku: l.product.name for l in order.lines}
    problems = []
    for check in result.lines:
        if check.seen < check.expected:
            problems.append(f"missing {check.expected - check.seen} {names[check.sku]}")
        elif check.seen > check.expected:
            problems.append(f"{check.seen - check.expected} extra {names[check.sku]}")
    problems += [f"unexpected {u}" for u in result.unexpected]
    if not problems:
        problems.append("the photo was not clear enough, please retake it")
    return "Inspection failed: " + "; ".join(problems) + ". Fix the box and inspect again."


class Station:
    def __init__(self, station_id: str, db: Database, vision: VisionClient, voice: VoiceAgent,
                 settings: Settings) -> None:
        self.id = station_id
        self._db, self._vision, self._voice, self._settings = db, vision, voice, settings
        self._lock = threading.Lock()
        # Seconds since 1970: keeps versions increasing across backend restarts, so a screen
        # never mistakes a restarted station's state for one it already showed (fits uint32).
        self.version = int(time.time())
        self.stage = Stage.SCAN_LABEL
        self.busy = False
        self.session_id: int | None = None
        self.order: Order | None = None
        self.item_index = 0
        self.attempt = 0
        self.inspection: InspectionResult | None = None
        self.inspection_id: int | None = None
        self.overridden = False
        self.alert: Alert | None = None
        self.last_result: dict | None = None
        self.packer = db.station_packer(station_id) or settings.default_packer
        self._restore()

    def _restore(self) -> None:
        """Pick up this station's in-progress parcel after a backend restart. Older
        in-progress sessions (left by earlier restarts) are closed as aborted."""
        sessions = self._db.open_sessions(self.id)
        current = sessions[0] if sessions else None
        order = self._db.order(current["order_id"]) if current else None
        if current and order and order.status == "open":
            self.session_id = current["id"]
            self.order = order
            try:
                self.stage = Stage(current["stage"])
            except ValueError:
                self.stage = Stage.PACKING
            self.item_index = min(current["item_index"], len(order.lines))
            inspections = self._db.inspections_of(self.session_id)
            if inspections:
                last = inspections[-1]
                raw = json.loads(last["result_json"])
                self.inspection = InspectionResult(
                    raw["verdict"], raw["confidence"],
                    [LineCheck(**line) for line in raw["lines"]], raw["unexpected"], raw["notes"])
                self.inspection_id = last["id"]
                self.overridden = bool(last["overridden"])
                self.attempt = len(inspections)
            stale = sessions[1:]
        else:
            stale = sessions
        for session in stale:
            self._db.end_session(session["id"], "aborted", "left open by a backend restart")

    # ---------- helpers (call with lock held) ----------
    def _changed(self, alert: Alert | None = None) -> None:
        self.alert = alert
        self.version += 1
        if alert is not None:  # stage 5 also records exceptions
            order_id = alert.order_id or (self.order.id if self.order else None)
            self._db.add_alert(self.id, self.session_id, order_id, alert.code, alert.message)

    def _require(self, *stages: Stage) -> None:
        if self.busy:
            raise WorkflowError(409, "busy", "Still working on the previous request")
        if self.stage not in stages:
            raise WorkflowError(409, "wrong_stage",
                                f"Not allowed in stage {self.stage.value}")

    def _save_photo(self, image: bytes, stage: str) -> tuple[int, str]:
        if not image:
            raise WorkflowError(400, "empty_photo", "Photo is empty")
        if len(image) > MAX_PHOTO_BYTES:
            raise WorkflowError(413, "photo_too_large", "Photo larger than 2 MB")
        folder = self._settings.data_dir / "photos" / self.id
        folder.mkdir(parents=True, exist_ok=True)
        name = f"{time.strftime('%Y%m%d-%H%M%S')}-{time.time_ns() % 1_000_000:06d}-{stage}.jpg"
        (folder / name).write_bytes(image)
        relative = f"photos/{self.id}/{name}"
        return self._db.add_photo(self.session_id, self.id, stage, relative), relative

    def _reset(self) -> None:
        self.stage = Stage.SCAN_LABEL
        self.session_id = None
        self.order = None
        self.item_index = 0
        self.attempt = 0
        self.inspection = None
        self.inspection_id = None
        self.overridden = False

    def _blocking_order_problem(self, order_id: str | None) -> tuple[Order | None, Alert | None]:
        if order_id is None:
            return None, Alert("unreadable_label", "Could not read the label. Try again.")
        order = self._db.order(order_id)
        if order is None:
            return None, Alert("unknown_order", f"Order {order_id} does not exist.", order_id)
        if order.status == "cancelled":
            return order, Alert("cancelled", f"Order {order_id} is cancelled. Do not ship.", order_id)
        if order.status == "packed" or self._db.has_completed_session(order_id):
            return order, Alert("duplicate", f"Order {order_id} was already packed.", order_id)
        return order, None

    # ---------- stage 1 + 4: label ----------
    def scan_label(self, image: bytes) -> None:
        with self._lock:
            self._require(Stage.SCAN_LABEL, Stage.FINAL_SCAN)
            if self.stage == Stage.SCAN_LABEL:
                self._identify(image)
            else:
                self._final_check(image)

    def _identify(self, image: bytes) -> None:
        photo_id, _ = self._save_photo(image, "label")
        order_id = self._vision.read_label(image)
        if order_id == DEMO_LABEL and self._settings.demo_rollover:
            order_id = order_for_demo_scan(self._db).id     # fresh ORD-20xx every run
        order, alert = self._blocking_order_problem(order_id)
        if alert:
            self._changed(alert)
            self._voice.say(self.id, alert.message)
            return
        self.order = order
        self.session_id = self._db.start_session(self.id, order.id, Stage.PACKING.value,
                                                 self.packer)
        self._db.attach_photo(photo_id, self.session_id)
        self.stage = Stage.PACKING
        self.item_index = 0
        self.last_result = None
        self._changed()
        self._voice.load_order(self.id, order_summary(order))
        self._voice.say(self.id, f"Order {order.id}. " + item_sentence(order, 0))

    def _final_check(self, image: bytes) -> None:
        self._save_photo(image, "final_label")
        order_id = self._vision.read_label(image)
        if (order_id == DEMO_LABEL and self._settings.demo_rollover
                and is_demo_order(self.order.id)):
            order_id = self.order.id                        # the demo label fits any demo order
        if order_id is not None and order_id != self.order.id:
            alert = Alert("mismatch", f"Label says {order_id}, but this box is {self.order.id}.")
        else:
            _, alert = self._blocking_order_problem(order_id)
        if alert:
            self._changed(alert)
            self._voice.say(self.id, alert.message)
            return
        # Stage 5: record and report.
        note = "inspection overridden by supervisor" if self.overridden else None
        self._db.set_order_status(self.order.id, "packed")
        self._db.end_session(self.session_id, "completed", note)
        self.last_result = {"order_id": self.order.id, "status": "completed",
                            "overridden": self.overridden, "at": time.time()}
        self._reset()
        self._changed()
        self._voice.say(self.id, "Parcel verified and recorded. Scan the next label.")

    # ---------- stage 2: guided packing ----------
    def next_item(self) -> str:
        with self._lock:
            self._require(Stage.PACKING)
            if self.item_index < len(self.order.lines):
                self.item_index += 1
                self._db.set_session_item(self.session_id, self.item_index)
            # Every accepted action is a new state version, even when nothing moved:
            # screens clear their "working" state only when the version changes.
            self._changed()
            sentence = self._current_sentence()
            self._voice.say(self.id, sentence)
            return sentence

    def repeat_item(self) -> str:
        with self._lock:
            self._require(Stage.PACKING)
            self._changed()   # acknowledge the tap (see next_item)
            sentence = self._current_sentence()
            self._voice.say(self.id, sentence)
            return sentence

    def _current_sentence(self) -> str:
        if self.item_index >= len(self.order.lines):
            return "All items packed. Tap inspect and take a photo of the open box."
        return item_sentence(self.order, self.item_index)

    def status_sentence(self) -> str:
        with self._lock:
            if self.order is None:
                return "No order yet. Scan a shipping label."
            done = self.item_index
            left = len(self.order.lines) - done
            return f"Order {self.order.id}: {done} items done, {left} left. " + (
                self._current_sentence() if self.stage == Stage.PACKING else "")

    # ---------- stage 3: inspection ----------
    def inspect(self, photos: list[bytes]) -> None:
        with self._lock:
            self._require(Stage.PACKING, Stage.INSPECTION)
            if not 1 <= len(photos) <= MAX_INSPECTION_PHOTOS:
                raise WorkflowError(400, "photo_count", "Send 1 to 3 photos")
            for photo in photos:
                self._save_photo(photo, "inspection")
            self.attempt += 1
            self.stage = Stage.INSPECTION
            self.busy = True
            self._changed()
            order, attempt, session_id = self.order, self.attempt, self.session_id
        try:  # slow network call without holding the lock; GET /state keeps working
            result = self._vision.inspect(photos, order)
            error = None
        except Exception as exc:  # noqa: BLE001
            result, error = None, exc
        with self._lock:
            self.busy = False
            if error is not None:
                self._changed(Alert("vision_error", "Inspection service failed. Try again."))
                return
            self.inspection = result
            self.overridden = False
            self.inspection_id = self._db.add_inspection(
                session_id, attempt, result.verdict, result.confidence, result.to_dict())
            if result.verdict == "pass":
                self.stage = Stage.FINAL_SCAN
                self._db.set_session_stage(session_id, Stage.FINAL_SCAN.value)
                self._changed()
                self._voice.say(self.id, "Inspection passed. Seal the box and scan the label.")
            else:
                self._db.set_session_stage(session_id, Stage.INSPECTION.value)
                sentence = inspection_sentence(result, order)
                self._changed(Alert("inspection_failed", sentence))
                self._voice.say(self.id, sentence)

    def override(self, pin: str) -> None:
        with self._lock:
            self._require(Stage.INSPECTION)
            if self.inspection is None or self.inspection.verdict != "fail":
                raise WorkflowError(409, "nothing_to_override", "No failed inspection to override")
            if pin != self._settings.supervisor_pin:
                self._changed(Alert("wrong_pin", "Wrong supervisor PIN."))
                return
            self._db.mark_overridden(self.inspection_id)
            self.overridden = True
            self.stage = Stage.FINAL_SCAN
            self._db.set_session_stage(self.session_id, Stage.FINAL_SCAN.value)
            self._changed()
            self._voice.say(self.id, "Supervisor override. Seal the box and scan the label.")

    # ---------- packer ----------
    def set_packer(self, name: str) -> None:
        with self._lock:
            self.packer = name.strip()[:64] or self._settings.default_packer
            self._db.set_station_packer(self.id, self.packer)
            if self.session_id is not None:   # the person at the station now owns this parcel
                self._db.set_session_packer(self.session_id, self.packer)
            self._changed()

    # ---------- abort ----------
    def abort(self) -> None:
        with self._lock:
            if self.busy:
                raise WorkflowError(409, "busy", "Still working on the previous request")
            if self.session_id is not None:
                self._db.end_session(self.session_id, "aborted", "aborted at station")
            self._reset()
            self._changed()

    # ---------- state for the device ----------
    def state(self) -> dict:
        with self._lock:
            lines = []
            if self.order:
                for line in self.order.lines:
                    lines.append({
                        "sku": line.sku, "name": line.product.name,
                        "variant": line.product.variant, "qty": line.qty,
                        "image_url": (f"/api/v1/products/{line.sku}/image"
                                      if line.product.image_path else None)})
            inspection = None
            if self.inspection:
                inspection = {**self.inspection.to_dict(), "attempt": self.attempt,
                              "overridden": self.overridden}
            return {
                "station_id": self.id,
                "packer": self.packer,
                "version": self.version,
                "stage": self.stage.value,
                "busy": self.busy,
                "order": {"id": self.order.id, "status": self.order.status} if self.order else None,
                "lines": lines,
                "packing": ({"index": self.item_index, "total": len(self.order.lines),
                             "done": self.item_index >= len(self.order.lines)}
                            if self.order else None),
                "inspection": inspection,
                "alert": ({"code": self.alert.code, "message": self.alert.message}
                          if self.alert else None),
                "last_result": self.last_result,
            }


class Stations:
    """Creates stations on first use (any station_id is accepted)."""

    def __init__(self, db: Database, vision: VisionClient, voice: VoiceAgent,
                 settings: Settings) -> None:
        self._args = (db, vision, voice, settings)
        self._stations: dict[str, Station] = {}
        self._lock = threading.Lock()

    def clear(self) -> None:
        """Forget all in-memory stations (they reload from the database on next use)."""
        with self._lock:
            self._stations.clear()

    def get(self, station_id: str) -> Station:
        with self._lock:
            if station_id not in self._stations:
                self._stations[station_id] = Station(station_id, *self._args)
            return self._stations[station_id]
