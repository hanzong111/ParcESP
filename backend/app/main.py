"""ParcESP backend: packing-station API. Contract: docs/parc/interfaces.md#http-api-backend.

Run (from backend/):  .venv/bin/uvicorn app.main:app --host 0.0.0.0 --port 8000 --reload
API docs:             http://localhost:8000/docs
Report:               http://localhost:8000/report
"""
from __future__ import annotations

import html
import io
import json
import logging
import time
from pathlib import Path as FilePath
from typing import Annotated

import segno
from fastapi import FastAPI, File, HTTPException, Path, Query, Request, UploadFile
from fastapi.middleware.cors import CORSMiddleware
from fastapi.responses import FileResponse, HTMLResponse, JSONResponse, Response
from pydantic import BaseModel, Field

from .config import Settings
from .db import Database
from .demo import reset_demo
from .vision import ORDER_ID_RE, VisionClient, make_vision, product_image_jpeg
from .voice import QueuedVoice, make_voice
from .web import make_router
from .workflow import MAX_PHOTO_BYTES, Stations, WorkflowError

logging.basicConfig(level=logging.INFO, format="%(asctime)s %(name)s %(levelname)s %(message)s")

StationId = Annotated[str, Path(pattern=r"^[A-Za-z0-9_-]{1,32}$")]
Sku = Annotated[str, Path(pattern=r"^[A-Za-z0-9_-]{1,32}$")]


class OverrideRequest(BaseModel):
    pin: str


class PackerRequest(BaseModel):
    name: str


class NewOrderLine(BaseModel):
    sku: str
    qty: int = Field(gt=0, le=99)


class NewOrderRequest(BaseModel):
    id: str
    lines: list[NewOrderLine] = Field(min_length=1, max_length=8)


async def read_photo(upload: UploadFile) -> bytes:
    data = await upload.read(MAX_PHOTO_BYTES + 1)
    if len(data) > MAX_PHOTO_BYTES:
        raise HTTPException(413, "photo larger than 2 MB")
    return data


def create_app(settings: Settings | None = None, vision: VisionClient | None = None,
               voice: QueuedVoice | None = None) -> FastAPI:
    settings = settings or Settings()
    db = Database(settings.data_dir)
    if db.is_empty() and settings.seed_file.is_file():
        db.load_seed(settings.seed_file)
    vision = vision or make_vision(settings)
    voice = voice or make_voice(settings)
    stations = Stations(db, vision, voice, settings)

    app = FastAPI(title="ParcESP backend", version="0.3.0")
    app.state.db, app.state.voice, app.state.stations = db, voice, stations
    app.add_middleware(CORSMiddleware, allow_origins=settings.cors_origins,
                       allow_methods=["*"], allow_headers=["*"])
    app.include_router(make_router(db, stations, read_photo))

    @app.exception_handler(WorkflowError)
    async def workflow_error(_: Request, exc: WorkflowError) -> JSONResponse:
        return JSONResponse({"code": exc.code, "message": exc.message}, status_code=exc.status)

    @app.get("/health")
    def health() -> dict:
        return {"status": "ok", "vision": settings.vision_mode, "voice": settings.voice_mode}

    # ---------------- device API ----------------
    @app.get("/api/v1/stations/{station_id}/state")
    def get_state(station_id: StationId) -> dict:
        return stations.get(station_id).state()

    @app.get("/api/v1/stations/{station_id}/voice")
    def get_voice(station_id: StationId) -> dict:
        """Agora join parameters for the device; starts the station's agent if needed."""
        return vars(voice.join_params(station_id))

    @app.post("/api/v1/stations/{station_id}/label")
    async def post_label(station_id: StationId, photo: UploadFile = File(...)) -> dict:
        """Stage 1 (scan_label) or stage 4 (final_scan): one JPEG of the shipping label."""
        station = stations.get(station_id)
        station.scan_label(await read_photo(photo))
        return station.state()

    @app.post("/api/v1/stations/{station_id}/next")
    def post_next(station_id: StationId) -> dict:
        station = stations.get(station_id)
        station.next_item()
        return station.state()

    @app.post("/api/v1/stations/{station_id}/repeat")
    def post_repeat(station_id: StationId) -> dict:
        station = stations.get(station_id)
        station.repeat_item()
        return station.state()

    @app.post("/api/v1/stations/{station_id}/inspect")
    async def post_inspect(station_id: StationId,
                           photos: list[UploadFile] = File(...)) -> dict:
        """Stage 3: 1-3 JPEGs of the open box. Blocks until the verdict is known."""
        station = stations.get(station_id)
        data = [await read_photo(p) for p in photos]
        import anyio

        await anyio.to_thread.run_sync(station.inspect, data)
        return station.state()

    @app.post("/api/v1/stations/{station_id}/override")
    def post_override(station_id: StationId, body: OverrideRequest) -> dict:
        station = stations.get(station_id)
        station.override(body.pin)
        return station.state()

    @app.post("/api/v1/stations/{station_id}/packer")
    def post_packer(station_id: StationId, body: PackerRequest) -> dict:
        station = stations.get(station_id)
        station.set_packer(body.name)
        return station.state()

    @app.post("/api/v1/stations/{station_id}/abort")
    def post_abort(station_id: StationId) -> dict:
        station = stations.get(station_id)
        station.abort()
        return station.state()

    @app.get("/api/v1/products/{sku}/image")
    def product_image(sku: Sku, size: int = Query(160, ge=32, le=480)) -> Response:
        product = db.product(sku)
        if not product or not product.image_path:
            raise HTTPException(404, "no image")
        path = settings.data_dir / product.image_path
        if not path.is_file():
            raise HTTPException(404, "image file missing")
        return Response(product_image_jpeg(path, size), media_type="image/jpeg")

    # ---------------- agent tools (called by Agora via PUBLIC_BASE_URL) ----------------
    # The agent speaks the returned sentence itself, so these never push speech.
    def tool(station_id: str, action) -> dict:
        try:
            return {"result": action(stations.get(station_id))}
        except WorkflowError as exc:
            return {"result": exc.message}

    @app.post("/agent-tools/{station_id}/next_step")
    def tool_next(station_id: StationId) -> dict:
        return tool(station_id, lambda s: s.next_step())

    @app.post("/agent-tools/{station_id}/repeat_step")
    def tool_repeat(station_id: StationId) -> dict:
        return tool(station_id, lambda s: s.repeat_step())

    @app.post("/agent-tools/{station_id}/station_status")
    def tool_status(station_id: StationId) -> dict:
        return tool(station_id, lambda s: s.status_sentence())

    @app.post("/agent-tools/{station_id}/take_photo")
    def tool_photo(station_id: StationId) -> dict:
        return tool(station_id, lambda s: s.take_photo())

    @app.get("/voice-test", response_class=HTMLResponse)
    def voice_test() -> str:
        """Browser stand-in for the device's audio (simulator demos): ?station=sim1."""
        return (FilePath(__file__).parent / "voice_test.html").read_text()

    # ---------------- admin / demo helpers ----------------
    @app.post("/api/v1/admin/seed")
    def reseed() -> dict:
        """Reset orders and history to backend/seed/demo.json (keeps product images)."""
        db.load_seed(settings.seed_file)
        stations.clear()
        return {"orders": db.order_ids()}

    @app.post("/api/v1/admin/demo-reset")
    def demo_reset() -> dict:
        """Presentation start point: mock history for other workers + one open real task
        (ORD-2000) for Hanz on st1/sim1. See app/demo.py."""
        result = reset_demo(db, settings)
        stations.clear()
        return result

    @app.post("/api/v1/admin/orders", status_code=201)
    def create_order(body: NewOrderRequest) -> dict:
        """Add a demo order (open). IDs must look like ORD-<digits> so labels can be read."""
        order_id = body.id.strip().upper()
        if not ORDER_ID_RE.match(order_id):
            raise HTTPException(422, "order IDs look like ORD-2000 (ORD- then 3-10 digits)")
        try:
            db.add_order(order_id, [(l.sku, l.qty) for l in body.lines])
        except ValueError as exc:
            raise HTTPException(409, str(exc)) from exc
        order = db.order(order_id)
        return {"id": order.id, "status": order.status,
                "lines": [{"sku": l.sku, "name": l.product.name, "qty": l.qty} for l in order.lines]}

    @app.put("/api/v1/admin/products/{sku}/image")
    async def put_product_image(sku: Sku, photo: UploadFile = File(...)) -> dict:
        """Upload a reference photo (used by inspection and shown on the device)."""
        if not db.product(sku):
            raise HTTPException(404, "unknown sku")
        data = await read_photo(photo)
        relative = f"products/{sku}.jpg"
        (settings.data_dir / relative).write_bytes(data)
        db.set_product_image(sku, relative)
        return {"sku": sku, "image_path": relative}

    @app.get("/api/v1/orders/{order_id}/label.png")
    def order_label(order_id: str) -> Response:
        """Printable demo shipping label: a QR code holding just the order ID. Any well-formed
        ID works (also unknown ones), so demos can show the "unknown order" alert."""
        if not ORDER_ID_RE.match(order_id):
            raise HTTPException(422, "order IDs look like ORD-1001")
        out = io.BytesIO()
        segno.make(order_id, error="m").save(out, kind="png", scale=10, border=4)
        return Response(out.getvalue(), media_type="image/png")

    # ---------------- report (stage 5) ----------------
    @app.get("/photos/{photo_id}")
    def photo(photo_id: int) -> FileResponse:
        relative = db.photo_path(photo_id)
        if not relative:
            raise HTTPException(404, "unknown photo")
        return FileResponse(settings.data_dir / relative, media_type="image/jpeg")

    @app.get("/dashboard", response_class=HTMLResponse)
    def live_dashboard(station: str = Query("sim1", pattern=r"^[A-Za-z0-9_-]{1,32}$")) -> str:
        """Live view: station state over the WebSocket, stats and history polled every 2 s."""
        return (DASHBOARD_HTML_PATH.read_text()).replace("__STATION__", station)

    @app.get("/report", response_class=HTMLResponse)
    def report() -> str:
        return render_report(db.report_rows())

    return app


DASHBOARD_HTML_PATH = FilePath(__file__).with_name("dashboard.html")


def _ts(value: float | None) -> str:
    return time.strftime("%Y-%m-%d %H:%M:%S", time.localtime(value)) if value else "—"


def render_report(rows: list[dict]) -> str:
    body = []
    for row in rows:
        attempts = []
        for insp in row["inspections"]:
            result = json.loads(insp["result_json"])
            counts = ", ".join(f"{l['sku']} {l['seen']}/{l['expected']}" for l in result["lines"])
            extra = f"; unexpected: {', '.join(result['unexpected'])}" if result["unexpected"] else ""
            flag = " (overridden)" if insp["overridden"] else ""
            attempts.append(f"#{insp['attempt']} {insp['verdict']}{flag} "
                            f"conf {insp['confidence']:.2f}: {counts}{extra}")
        photos = "".join(
            f'<a href="/photos/{p["id"]}" title="{html.escape(p["stage"])}">'
            f'<img src="/photos/{p["id"]}" loading="lazy"></a>' for p in row["photos"])
        body.append(
            "<tr>"
            f"<td>{row['id']}</td><td>{html.escape(row['station_id'])}</td>"
            f"<td>{html.escape(row['packer'])}</td>"
            f"<td>{html.escape(row['order_id'])}</td>"
            f"<td class='{html.escape(row['status'])}'>{html.escape(row['status'])}</td>"
            f"<td>{html.escape(row['stage'])}</td>"
            f"<td>{_ts(row['started_at'])}<br>{_ts(row['ended_at'])}</td>"
            f"<td>{'<br>'.join(html.escape(a) for a in attempts) or '—'}"
            f"{'<br><em>' + html.escape(row['note']) + '</em>' if row['note'] else ''}</td>"
            f"<td class='photos'>{photos}</td></tr>")
    rows_html = "".join(body) or "<tr><td colspan=9>No parcels yet.</td></tr>"
    return f"""<!doctype html><html><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<meta http-equiv="refresh" content="10"><title>ParcESP report</title>
<style>
body{{font:14px system-ui,sans-serif;margin:24px;color:#222}}
table{{border-collapse:collapse;width:100%}} td,th{{border-bottom:1px solid #ddd;padding:6px;text-align:left;vertical-align:top}}
.completed{{color:#137333;font-weight:600}} .aborted{{color:#b3261e}} .in_progress{{color:#8a5a00}}
.photos img{{height:64px;margin:0 4px 4px 0;border-radius:4px}}
</style></head><body><h1>ParcESP packing report</h1>
<table><tr><th>#</th><th>Station</th><th>Packer</th><th>Order</th><th>Status</th><th>Stage</th>
<th>Started / ended</th><th>Inspections</th><th>Photos</th></tr>{rows_html}</table>
</body></html>"""


app = create_app()
