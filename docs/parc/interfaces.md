# ParcESP interfaces (the contracts)

These are the only points where parts touch. Change them freely, but **in the same
commit update this file and tell the team** (group chat is enough). Adding things (new
enum value at the end, new endpoint) is safe; renaming or removing breaks someone.

## app_ui (frontend)

Header: [`projects/parc/components/app_ui/include/app_ui.h`](../../projects/parc/components/app_ui/include/app_ui.h)

| Direction | API | Thread rule |
| --- | --- | --- |
| UI → app_session | `on_action(SCAN_LABEL / NEXT / REPEAT / INSPECT / ABORT, ctx)` | GSP render task; must not block |
| UI → app_session | `on_override(pin, ctx)` (digits) | GSP render task; must not block |
| app_session → UI | `app_ui_show(handle, &view)` on every state change | Any task; strings copied |

`app_ui_view_t` is everything the packing screen shows, per stage:

| `view.stage` | Show |
| --- | --- |
| `SCAN_LABEL` | "Scan a shipping label" button; `last_order_id` result after a parcel |
| `PACKING` | Current pick: `item_name`, `item_variant`, `item_qty`, product picture for `item_sku`, progress `item_index`/`item_total`; Next / Repeat; Inspect when `packing_done` |
| `INSPECTION` | Failed inspection: `units_verified`/`units_required`, `inspection_problem`; Inspect again; supervisor PIN |
| `FINAL_SCAN` | "Seal the box and scan the label" button |
| `OFFLINE` | Backend unreachable |

Always: `alert_code`/`alert_message` banner when non-empty (cancelled, duplicate, mismatch,
inspection_failed, wrong_pin, device), `busy` spinner, `voice` indicator, `order_id`.

Legacy `TALK_START`/`TALK_STOP` and `app_ui_set_status`/`set_message` remain for the
template; `app_session` maps `TALK_START` to "the obvious next action" so the template's
single button can walk the whole flow.

## app_agora (agora)

Header: [`projects/parc/components/app_agora/include/app_agora.h`](../../projects/parc/components/app_agora/include/app_agora.h)

| Direction | API | Notes |
| --- | --- | --- |
| app_session → Agora | `app_agora_create(callbacks, &h)` | Once at boot |
| app_session → Agora | `app_agora_join(h, &params)` | Params from `GET /stations/{id}/voice`; one long-lived channel per station; non-blocking |
| app_session → Agora | `app_agora_leave(h)`, `app_agora_set_mic_muted(h, bool)` | Non-blocking |
| Agora → app_session | `on_state(IDLE/JOINING/JOINED/FAILED, reason, ctx)` | Agora task; must not block. On `FAILED` the session leaves and retries every 10 s |
| Agora → app_session | `on_remote_speaking(bool, ctx)` | Optional |

`app_agora_join_params_t`: `app_id` (< 64 B), `channel` (< 64 B), `token` (< 512 B), `uid` (u32).

## app_backend (backend, device side)

Header: [`projects/parc/components/app_backend/include/app_backend.h`](../../projects/parc/components/app_backend/include/app_backend.h).
A thin client for the HTTP API below; one owner task; every call blocks.

| API | HTTP | Timeout |
| --- | --- | --- |
| `app_backend_get_state(h, &state)` | `GET /stations/{id}/state` | 5 s |
| `app_backend_post_label(h, &photo, &state)` | `POST .../label` | 30 s |
| `app_backend_post_inspection(h, photos, n, &state)` | `POST .../inspect` (1–3) | 90 s |
| `app_backend_post_action(h, NEXT/REPEAT/ABORT, &state)` | `POST .../next` etc. | 5 s |
| `app_backend_post_override(h, pin, &state)` | `POST .../override` | 5 s |
| `app_backend_get_voice(h, &join)` | `GET .../voice` | 20 s |

Errors: `ESP_ERR_INVALID_STATE` = 409 (wrong stage / busy), `ESP_ERR_INVALID_SIZE` = photo
rejected, `ESP_ERR_TIMEOUT`/`ESP_FAIL` = network, `ESP_ERR_INVALID_RESPONSE` = bad JSON.
Business problems are `ESP_OK` with `state.has_alert`.

## app_camera (owner to be decided)

Header: [`projects/parc/components/app_camera/include/app_camera.h`](../../projects/parc/components/app_camera/include/app_camera.h).
`app_camera_capture(h, LABEL | PARCEL, &photo)` → JPEG (~1280 px, ≤ 1 MB), then
`app_camera_release()`. **Stub today:** every photo is a built-in picture of the
`ORD-1001` label, so the whole flow runs against the backend without a camera.

## HTTP API (backend)

Server: [`backend/`](../../backend). Live, clickable docs at `http://<laptop-ip>:8000/docs`.
JSON responses, UTF-8. `{station_id}` matches `[A-Za-z0-9_-]{1,32}`; the demo uses `st1`.

### Station state — what the device shows

`GET /api/v1/stations/{station_id}/state` — poll about once a second; redraw only when
`version` changes. Every action below also returns this same object.

```json
{
  "station_id": "st1",
  "packer": "Demo Packer",
  "version": 7,
  "stage": "packing",
  "busy": false,
  "order": {"id": "ORD-1001", "status": "open"},
  "lines": [
    {"sku": "MUG-BLU", "name": "Ceramic mug", "variant": "Blue, 350 ml", "qty": 2,
     "image_url": "/api/v1/products/MUG-BLU/image"},
    {"sku": "NB-A5", "name": "Notebook", "variant": "A5, dotted", "qty": 1, "image_url": null}
  ],
  "packing": {"index": 0, "total": 2, "done": false},
  "inspection": null,
  "alert": null,
  "last_result": null
}
```

| Field | Meaning |
| --- | --- |
| `stage` | `scan_label` (stage 1, idle) → `packing` (2) → `inspection` (3, after a failed attempt) → `final_scan` (4). Stage 5 happens on a good final scan; the station goes back to `scan_label` with `last_result` set |
| `busy` | `true` while an inspection is running; actions return `409 busy` |
| `packing.index` | Current line (0-based); equals `total` when everything is packed (`done: true`) |
| `inspection` | After stage 3: `{verdict: pass|fail, confidence, attempt, overridden, lines: [{sku, expected, seen}], unexpected: [text], notes}` |
| `alert` | `null` or `{code, message}` to show prominently. Codes: `unreadable_label`, `unknown_order`, `cancelled`, `duplicate`, `mismatch`, `inspection_failed`, `wrong_pin`, `vision_error` |
| `last_result` | Shown on the idle screen after a parcel: `{order_id, status: "completed", overridden, at}` |
| `image_url` | Device-sized JPEG of the product (`?size=32..480`, default 160, square), or `null` |

### Actions

| Method & path | Stage | Body | Effect |
| --- | --- | --- | --- |
| `POST /api/v1/stations/{id}/label` | `scan_label`, `final_scan` | multipart `photo` (JPEG ≤ 2 MB, ~1280 px) | Stage 1: read order, check cancelled/duplicate, start packing. Stage 4: label must match; then record (stage 5) |
| `POST /api/v1/stations/{id}/next` | `packing` | — | Next item (voice says it) |
| `POST /api/v1/stations/{id}/repeat` | `packing` | — | Voice repeats the current item |
| `POST /api/v1/stations/{id}/inspect` | `packing`, `inspection` | multipart `photos` ×1–3 (JPEG ≤ 2 MB each) | Stage 3; **blocks** until the verdict (allow 60 s) |
| `POST /api/v1/stations/{id}/override` | `inspection` | `{"pin": "1234"}` | Supervisor passes a failed inspection |
| `POST /api/v1/stations/{id}/abort` | any | — | Drop the current parcel (recorded as aborted) |
| `POST /api/v1/stations/{id}/packer` | any | `{"name": "Alex"}` | Who is packing at this station (default "Demo Packer"); stored on each parcel |
| `GET /api/v1/stations/{id}/voice` | any | — | Agora join params `{app_id, channel, token, uid}` for `app_agora`; starts the station's agent |
| `GET /api/v1/products/{sku}/image?size=160` | — | — | Product picture for the screen |

Errors: `409 {"code": "wrong_stage" | "busy" | "nothing_to_override", "message"}`,
`400`/`413` for bad photos, `422` for bad input. Business problems (cancelled order, failed
inspection, …) are **not** HTTP errors: they come back as `200` with `alert` set.

## Web station API (frontend, Next.js) — camelCase

Same backend-owned state and actions as the device, with **camelCase** keys and ISO 8601
UTC timestamps. The web station renders state and calls actions; it runs **no packing
rules** of its own. CORS allows `http://localhost:3000` (or proxy `/api/*` in Next.js).

| Method & path | Returns |
| --- | --- |
| `GET /api/v1/web/stations/{id}/state` | Station state as above, camelCase (`stationId`, `lastResult.orderId`, `imageUrl`, …) |
| `WS /api/v1/web/stations/{id}/events` | Pushes `{"type": "state", "state": {...}}` on connect and on every change. Use this instead of polling |
| `POST /api/v1/web/stations/{id}/{next,repeat,abort}` | camelCase state |
| `POST /api/v1/web/stations/{id}/override` `{"pin"}`, `/packer` `{"name"}` | camelCase state |
| `POST /api/v1/web/stations/{id}/label` (multipart `photo`), `/inspect` (multipart `photos` ×1–3) | camelCase state (lets the web test the flow with uploaded photos) |
| `GET /api/v1/web/products` | `[{sku, name, variant, imageUrl}]` |
| `GET /api/v1/web/orders`, `GET /api/v1/web/orders/{orderId}` | `{id, status, lines: [{sku, name, variant, imageUrl, qty}]}` (lookup is case-insensitive) |
| `GET /api/v1/web/history?search=&from=&to=&limit=` | Parcels, newest first: `{sessionId, stationId, orderId, packer, status, stage, startedAt, endedAt, durationSeconds, attempts, firstPass, overridden, note, inspections: [...], photos: [{id, stage, url, takenAt}]}`. `search` matches order, packer, station; `from`/`to` filter on end (or start) time |
| `GET /api/v1/web/dashboard` | `{totals: {parcels, completed, aborted, inProgress}, firstPassRate, overrides, averageDurationSeconds, ordersByHour: [{hour, count}], perPacker: [{packer, completed, averageDurationSeconds, firstPassRate}], exceptions: {code: count}, recentExceptions: [{code, message, orderId, stationId, at}]}` |

Photos and product images: `GET /photos/{id}`, `GET /api/v1/products/{sku}/image?size=`.

### Voice agent tools (called by Agora, not the device)

`POST /agent-tools/{station_id}/next_item`, `/repeat_item`, `/order_status` →
`{"result": "<sentence>"}`. Reached through `PUBLIC_BASE_URL` (cloudflared/ngrok).

### Demo / admin

| Method & path | Purpose |
| --- | --- |
| `GET /report` | Web report: every parcel, attempts, photos, times (auto-refreshes) |
| `GET /api/v1/orders/{order_id}/label.png` | Printable QR label for a demo order |
| `PUT /api/v1/admin/products/{sku}/image` | Upload a product reference photo (multipart `photo`) |
| `POST /api/v1/admin/seed` | Reset orders and history to `backend/seed/demo.json` |
| `GET /health` | `{"status": "ok", "vision": "mock"|"openai", "voice": "mock"|"agora"}` |

Not needed for the hackathon: device auth, HTTPS on the local network.
