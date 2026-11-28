# Frontend architecture plan (for backend)

> **Superseded in part (2026-11-28, agreed by the team lead):** the backend owns the
> 5-stage packing workflow (label → voice-guided packing → vision inspection → final label
> check → record). There is **no per-product scanning**; the browser runs **no packing
> rules** and only renders backend state and calls its actions. The built web API is in
> [interfaces.md § Web station API](interfaces.md#web-station-api-frontend-nextjs--camelcase):
> camelCase as requested here, under `/api/v1/web`, with a state WebSocket, history and
> dashboard. Voice commands use agent tools, not transcripts. Sections below that assume
> browser-owned state, `product_scanned` events or `/fulfilments` are out of date.

Status: **proposal**, 2026-11-28.
When backend builds an endpoint below, move its contract into `interfaces.md` in the
same commit (team rule).

## TL;DR for backend

ParcESP's product is now a **hands-free packing assistant**: a worker scans a shipping
label, the voice agent tells them which item to pick, they scan each product, and the
order is saved when everything is verified. Today the backend only starts/stops voice
sessions. To support the frontend it needs, in order:

1. **Orders API** (P0): products, order lookup by label, save fulfilment, history,
   dashboard. Shapes are already fixed by the frontend; see [§ Orders API](#p0--orders-api).
2. **Station event stream** (P1): one WebSocket that pushes scans, voice commands and
   device status to the web station. See [§ Station events](#p1--station-events).
3. **Voice tied to packing** (P1): turn the agent's transcripts into commands and make
   the agent speak the packing instructions. See [§ Voice](#p1--voice-commands-and-spoken-instructions).
4. **Device screen data** (P2): a small "current pick" state for the Mosaico screen.

Nothing in the existing `/api/v1/sessions` contract changes.

## Two frontends

| | Web station (`frontend/`) | Device screen (`projects/parc/components/app_ui/`) |
| --- | --- | --- |
| Tech | Next.js 15, React 19, Tailwind | Native C, GSP scene, 480×480 |
| Runs on | Laptop/tablet browser at the packing bench | The Mosaico |
| Shows | Current order, pick list, scan feedback, history, dashboard | Voice status (+ current pick, P2) |
| Talks to | `backend/` over HTTP + WebSocket | `app_session` only (C API) |

The Mosaico **cannot** run the Next.js app (no browser/JS on the ESP32-S31), so the web
station is a separate client of the same backend.

```
 Web station (Next.js)                    backend/ (FastAPI)                 Mosaico
 ┌───────────────────┐   REST /api/v1/*   ┌───────────────────────┐  HTTP   ┌──────────────┐
 │ workstation UI    │ ─────────────────▶ │ orders, fulfilments,  │ ◀────── │ app_backend  │
 │ fulfilmentEngine  │                    │ dashboard  (NEW)      │         │ (sessions +  │
 │ (pick/scan rules) │ ◀── WebSocket ──── │ station event hub(NEW)│ ◀────── │  events NEW) │
 └───────────────────┘   station events   │ sessions (EXISTS)     │         └──────┬───────┘
                                          │ Agora agent control   │                │ audio
                                          └──────────┬────────────┘                ▼
                                                     └────── REST ──────▶ Agora ConvoAI agent
```

## What exists in `frontend/` today

- `src/types/index.ts`: domain types (`Product`, `Order`, `FulfilmentRecord`,
  `StationEvent`, `DashboardStats`). **These are the JSON shapes backend must return.**
- `src/lib/fulfilmentEngine.ts`: pure packing rules (scan → `correct` / `wrong_product` /
  `out_of_sequence` / `excess` / …, "next", "complete"). Runs in the browser.
  `validateRecordAgainstOrder()` is the server-side check backend should port.
- `src/lib/instructions.ts`: the sentences the assistant speaks for each event.
- `src/services/orderService.ts`: `OrderService` interface with a mock (localStorage)
  and an HTTP client. `NEXT_PUBLIC_API_MODE=http` switches to the backend.
- `src/services/hardware.ts`: WebSocket client for station events (auto-reconnect).
- `src/services/voice.ts`: transcript → command parser, browser TTS fallback,
  `requestAgoraSession()`.
- `src/mocks/`: seed data (13 products, open orders, history). Backend can import the
  same data as its first seed.
- Pages and components (`src/app`, `src/components`) are **not built yet**; frontend
  builds them against the mock while backend builds the API.

## Rules both sides follow

- **Base path** `/api/v1`, like the existing API. The frontend proxies `/api/*` to the
  backend with a Next.js rewrite, so backend needs no CORS in dev. (If you'd rather
  allow CORS, allow `http://localhost:3000`.)
- **JSON is camelCase** (`labelBarcode`, `durationSeconds`), matching the TS types. In
  FastAPI use `alias_generator=to_camel` + `populate_by_name=True` on the models. The
  existing device endpoints stay snake_case: don't change them.
- **Timestamps** are ISO 8601 UTC strings (`2026-11-28T08:12:00Z`).
- **Errors**: `{"error": "<message>", "code": "<CODE>", ...}`; codes listed per endpoint.
- **Secrets**: `frontend/.env.example` lists `AGORA_*` server variables from an earlier
  design. They move to `backend/.env`; the frontend will hold no secrets.
- **Storage**: SQLite (or in-memory for the demo) seeded from `frontend/src/mocks/`.

## P0 — Orders API

Matches `httpOrderService` in `frontend/src/services/orderService.ts` one to one.

| Method + path | Returns | Errors |
| --- | --- | --- |
| `GET /api/v1/products` | `Product[]` (catalogue) | — |
| `GET /api/v1/orders/{labelBarcode}` | `Order` | `404 {code:"ORDER_NOT_FOUND", barcode}`; `409 {code:"ALREADY_FULFILLED", orderId}` |
| `POST /api/v1/fulfilments` body `FulfilmentRecord` | `201` saved `FulfilmentRecord` | `404` order unknown; `409 ALREADY_FULFILLED`; `422 {error, details: string[]}` when `validateRecordAgainstOrder` fails |
| `GET /api/v1/fulfilments?search=&from=&to=` | `FulfilmentRecord[]`, newest first | — |
| `GET /api/v1/dashboard` | `DashboardStats` | — |

Notes:

- Label lookup is case-insensitive (trim + upper-case), as in the mock.
- `POST /fulfilments` must **re-validate** against the stored order: every line present,
  `verified == quantity`, no extra SKUs. The browser's result is not trusted.
- One fulfilment per order (`409` on the second).
- `search` matches order ID, label barcode, customer or packer; `from`/`to` are ISO
  dates on `completedAt`. Port `filterHistory()` and `computeDashboardStats()` from
  `frontend/src/lib/stats.ts` (accuracy, orders by hour, per-packer stats, exceptions).

## P1 — Station events

The web station reacts only to an event bus (`src/services/events.ts`); the simulator,
keyboard-wedge scanners and the device all publish the same events. Backend relays
device events to the browser.

**Browser ← backend:** `WS /api/v1/stations/{stationId}/events`. Each message is one JSON
object (the `source` and `id` fields are added by the frontend):

```json
{"type": "label_scanned",   "barcode": "PCL1000231",    "deviceId": "parc-dev-1"}
{"type": "product_scanned", "barcode": "5012345678900", "deviceId": "parc-dev-1"}
{"type": "voice_command",   "command": "next", "transcript": "next one please"}
{"type": "device_status",   "device": "scanner" | "voice", "connected": true}
```

`command` is one of `next`, `repeat`, `complete`, `status`, `help`, `cancel`.

**Device → backend:** `POST /api/v1/stations/{stationId}/events` with the same body
(`202`). This needs a new `app_backend_post_event()` on the device (backend's part).
Station ID: one per bench (`PACK-01`); map `device_id → station_id` in backend config.

Backend should send `device_status` `voice` connected/disconnected when a session
starts/stops, so the station can show whether the headset/device is live.

## P1 — Voice commands and spoken instructions

The packing flow needs voice both ways:

- **Worker → station:** the Agora agent hears "next", "done", "how many left". Backend
  gets the transcript (Agora ConvoAI transcript/webhook), maps it to a command with the
  same rules as `parseVoiceCommand()` in `src/services/voice.ts` (or asks the LLM to
  return one of the six commands), and publishes a `voice_command` event.
- **Station → worker:** the station decides what to say (`src/lib/instructions.ts`,
  e.g. "Wrong product. Put it back. Scan Wireless Earbuds Pro."). Proposed:
  `POST /api/v1/stations/{stationId}/say {"text": "..."}` and backend makes the agent
  speak it (ConvoAI "speak"/inject-text API). Until that exists the browser reads it
  aloud with speech synthesis.
- **Agent prompt:** short, imperative, packing-only; it should not invent pick
  instructions itself: the station is the source of truth for what to pick.

The web station does **not** join the RTC channel itself: audio stays on the Mosaico.
So `requestAgoraSession()` / `/api/agora/session` in `voice.ts` will be removed unless
we decide the browser is the mic (see open questions).

## P2 — Device screen data

`app_ui` today shows only voice status. To show the current pick on the Mosaico we'd add
to `app_ui.h` (frontend's contract, backend's `app_session` calls it):

```c
typedef struct {
    const char *order_ref;   /* "118204" */
    const char *item_name;   /* "Wireless Earbuds Pro, Matte Black" */
    uint16_t    verified, required, units_done, units_total;
} app_ui_pick_t;
esp_gsp_err_t app_ui_set_pick(app_ui_handle_t h, const app_ui_pick_t *pick_or_null);
```

Backend would push that state to the device (simplest: the device polls
`GET /api/v1/stations/{stationId}/state` every second, or reuse the event socket).
Only do this after P0 and P1 work end to end.

## Open questions (decide together)

1. **Where do barcodes come from?** A USB/BT scanner on the laptop (keyboard wedge, no
   backend work), a scanner wired to the Mosaico, or the Mosaico camera? This decides
   whether the device ever sends `label_scanned` / `product_scanned`.
2. **Who owns pack state?** Proposed: the browser (as built). If the device or voice
   must work without the browser open, the engine moves to the backend and the
   browser only renders it; that's a much bigger backend change.
3. **Mic:** Mosaico (default, matches architecture.md) or browser.
4. **Packer identity:** hard-coded `"Demo Packer"` for the demo, or a simple login?

## Suggested order

1. Backend: `GET /products`, `GET /orders/{label}`, `POST /fulfilments` with seed data;
   frontend switches to `NEXT_PUBLIC_API_MODE=http`. First full packing run.
2. Backend: history + dashboard endpoints.
3. Backend: events WebSocket + POST; frontend sets `NEXT_PUBLIC_HARDWARE_WS_URL`.
4. Backend + Agora: transcripts → `voice_command`, `/say` → agent speech.
5. Frontend + backend: device pick screen (P2).
