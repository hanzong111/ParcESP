"""Web station API (Next.js): camelCase JSON under /api/v1/web.

The web station is a viewer/controller of the SAME backend-owned station state as the
device: it renders state, history and the dashboard, and its buttons call the same
workflow actions. It runs no packing rules of its own.
"""
from __future__ import annotations

import asyncio
import json
import re
from collections import Counter, defaultdict
from datetime import datetime, timezone
from typing import Annotated, Any, Callable

from fastapi import APIRouter, File, HTTPException, Path, Query, UploadFile, WebSocket, WebSocketDisconnect
from pydantic import BaseModel

from .db import Database, Order, Product
from .workflow import Station, Stations

StationId = Annotated[str, Path(pattern=r"^[A-Za-z0-9_-]{1,32}$")]
STATE_PUSH_INTERVAL_S = 0.25


def to_camel(key: str) -> str:
    head, *rest = key.split("_")
    return head + "".join(word.capitalize() for word in rest)


def camel(value: Any) -> Any:
    """Recursively camelCase dict keys (values untouched)."""
    if isinstance(value, dict):
        return {to_camel(k): camel(v) for k, v in value.items()}
    if isinstance(value, list):
        return [camel(v) for v in value]
    return value


def iso(ts: float | None) -> str | None:
    if ts is None:
        return None
    return datetime.fromtimestamp(ts, timezone.utc).isoformat(timespec="seconds").replace("+00:00", "Z")


def parse_iso(text: str | None) -> float | None:
    if not text:
        return None
    try:
        value = datetime.fromisoformat(text.replace("Z", "+00:00"))
    except ValueError as exc:
        raise HTTPException(422, f"bad date: {text}") from exc
    if value.tzinfo is None:
        value = value.replace(tzinfo=timezone.utc)
    return value.timestamp()


def web_state(station: Station) -> dict:
    state = station.state()
    if state["last_result"]:
        state["last_result"] = {**state["last_result"], "at": iso(state["last_result"]["at"])}
    return camel(state)


def product_json(p: Product) -> dict:
    return {"sku": p.sku, "name": p.name, "variant": p.variant,
            "imageUrl": f"/api/v1/products/{p.sku}/image" if p.image_path else None}


def order_json(o: Order) -> dict:
    return {"id": o.id, "status": o.status,
            "lines": [{**product_json(l.product), "qty": l.qty} for l in o.lines]}


def history_record(row: dict) -> dict:
    inspections = []
    for insp in row["inspections"]:
        result = json.loads(insp["result_json"])
        inspections.append({"attempt": insp["attempt"], "verdict": insp["verdict"],
                            "confidence": insp["confidence"], "overridden": bool(insp["overridden"]),
                            "lines": result["lines"], "unexpected": result["unexpected"]})
    ended = row["ended_at"]
    return camel({
        "session_id": row["id"], "station_id": row["station_id"], "order_id": row["order_id"],
        "packer": row["packer"], "status": row["status"], "stage": row["stage"],
        "started_at": iso(row["started_at"]), "ended_at": iso(ended),
        "duration_seconds": round(ended - row["started_at"], 1) if ended else None,
        "attempts": len(inspections),
        "first_pass": bool(inspections) and inspections[0]["verdict"] == "pass",
        "overridden": any(i["overridden"] for i in inspections),
        "note": row["note"],
        "inspections": inspections,
        "photos": [{"id": p["id"], "stage": p["stage"], "url": f"/photos/{p['id']}",
                    "taken_at": iso(p["taken_at"])} for p in row["photos"]],
    })


def dashboard(rows: list[dict], alerts: list[dict]) -> dict:
    records = [history_record(r) for r in rows]
    done = [r for r in records if r["status"] == "completed"]
    status_counts = Counter(r["status"] for r in records)

    def avg(values: list[float]) -> float | None:
        return round(sum(values) / len(values), 1) if values else None

    def first_pass_rate(items: list[dict]) -> float | None:
        return round(sum(r["firstPass"] for r in items) / len(items), 3) if items else None

    by_hour = Counter(r["endedAt"][:13] + ":00:00Z" for r in done)
    per_packer: dict[str, list[dict]] = defaultdict(list)
    for r in done:
        per_packer[r["packer"]].append(r)
    return {
        "totals": {"parcels": len(records), "completed": status_counts["completed"],
                   "aborted": status_counts["aborted"], "inProgress": status_counts["in_progress"]},
        "firstPassRate": first_pass_rate(done),
        "overrides": sum(r["overridden"] for r in done),
        "averageDurationSeconds": avg([r["durationSeconds"] for r in done]),
        "ordersByHour": [{"hour": h, "count": c} for h, c in sorted(by_hour.items())],
        "perPacker": [{"packer": name, "completed": len(items),
                       "averageDurationSeconds": avg([r["durationSeconds"] for r in items]),
                       "firstPassRate": first_pass_rate(items)}
                      for name, items in sorted(per_packer.items())],
        "exceptions": dict(Counter(a["code"] for a in alerts)),
        "recentExceptions": [{"code": a["code"], "message": a["message"], "orderId": a["order_id"],
                              "stationId": a["station_id"], "at": iso(a["created_at"])}
                             for a in alerts[:10]],
    }


class PackerRequest(BaseModel):
    name: str


class OverrideRequest(BaseModel):
    pin: str


def make_router(db: Database, stations: Stations,
                read_photo: Callable[[UploadFile], Any]) -> APIRouter:
    r = APIRouter(prefix="/api/v1/web", tags=["web station"])

    @r.get("/products")
    def products() -> list[dict]:
        return [product_json(p) for p in db.products()]

    @r.get("/orders")
    def orders() -> list[dict]:
        return [order_json(o) for o in db.orders()]

    @r.get("/orders/{order_id}")
    def order(order_id: str) -> dict:
        found = db.order(order_id.strip().upper())
        if not found:
            raise HTTPException(404, "order not found")
        return order_json(found)

    @r.get("/history")
    def history(search: str = "", from_: Annotated[str | None, Query(alias="from")] = None,
                to: str | None = None, limit: int = Query(200, ge=1, le=1000)) -> list[dict]:
        start, end = parse_iso(from_), parse_iso(to)
        needle = search.strip().lower()
        out = []
        for row in db.report_rows(limit):
            when = row["ended_at"] or row["started_at"]
            if start is not None and when < start or end is not None and when > end:
                continue
            haystack = f"{row['order_id']} {row['packer']} {row['station_id']}".lower()
            if needle and needle not in haystack:
                continue
            out.append(history_record(row))
        return out

    @r.get("/dashboard")
    def get_dashboard() -> dict:
        return dashboard(db.report_rows(1000), db.alerts())

    # ----- station: same state and actions as the device, camelCase -----
    @r.get("/stations/{station_id}/state")
    def state(station_id: StationId) -> dict:
        return web_state(stations.get(station_id))

    def act(station_id: str, action: Callable[[Station], Any]) -> dict:
        station = stations.get(station_id)
        action(station)
        return web_state(station)

    @r.post("/stations/{station_id}/next")
    def next_(station_id: StationId) -> dict:
        return act(station_id, lambda s: s.next_item())

    @r.post("/stations/{station_id}/repeat")
    def repeat(station_id: StationId) -> dict:
        return act(station_id, lambda s: s.repeat_item())

    @r.post("/stations/{station_id}/abort")
    def abort(station_id: StationId) -> dict:
        return act(station_id, lambda s: s.abort())

    @r.post("/stations/{station_id}/override")
    def override(station_id: StationId, body: OverrideRequest) -> dict:
        return act(station_id, lambda s: s.override(body.pin))

    @r.post("/stations/{station_id}/packer")
    def packer(station_id: StationId, body: PackerRequest) -> dict:
        return act(station_id, lambda s: s.set_packer(body.name))

    @r.post("/stations/{station_id}/label")
    async def label(station_id: StationId, photo: UploadFile = File(...)) -> dict:
        data = await read_photo(photo)
        return act(station_id, lambda s: s.scan_label(data))

    @r.post("/stations/{station_id}/inspect")
    async def inspect(station_id: StationId, photos: list[UploadFile] = File(...)) -> dict:
        import anyio

        data = [await read_photo(p) for p in photos]
        station = stations.get(station_id)
        await anyio.to_thread.run_sync(station.inspect, data)
        return web_state(station)

    @r.websocket("/stations/{station_id}/events")
    async def events(socket: WebSocket, station_id: str) -> None:
        """Pushes {"type": "state", "state": {...}} on connect and on every change."""
        if not re.fullmatch(r"[A-Za-z0-9_-]{1,32}", station_id):
            await socket.close(code=1008)
            return
        await socket.accept()
        station = stations.get(station_id)
        last = -1
        try:
            while True:
                if station.version != last:
                    state = web_state(station)
                    last = state["version"]
                    await socket.send_json({"type": "state", "state": state})
                await asyncio.sleep(STATE_PUSH_INTERVAL_S)
        except (WebSocketDisconnect, RuntimeError):
            return

    return r
