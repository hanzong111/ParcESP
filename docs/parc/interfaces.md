# ParcESP interfaces (the contracts)

These are the only points where parts touch. Change them freely, but **in the same
commit update this file and tell the team** (group chat is enough). Adding things (new
enum value at the end, new endpoint) is safe; renaming or removing breaks someone.

## app_ui (frontend)

Header: [`projects/parc/components/app_ui/include/app_ui.h`](../../projects/parc/components/app_ui/include/app_ui.h)

| Direction | API | Thread rule |
| --- | --- | --- |
| UI → app_session | `on_action(APP_UI_ACTION_TALK_START / _STOP, ctx)` | Runs on the GSP render task; must not block |
| app_session → UI | `app_ui_set_status(handle, app_ui_status_t)` | Any task |
| app_session → UI | `app_ui_set_message(handle, utf8 or NULL)` | Any task; string copied |

Statuses: `IDLE`, `CONNECTING`, `LISTENING`, `SPEAKING`, `ERROR`. The frontend must
design a screen state for each.

## app_agora (agora)

Header: [`projects/parc/components/app_agora/include/app_agora.h`](../../projects/parc/components/app_agora/include/app_agora.h)

| Direction | API | Notes |
| --- | --- | --- |
| app_session → Agora | `app_agora_create(callbacks, &h)` | Once, after Wi-Fi is up |
| app_session → Agora | `app_agora_join(h, &params)` | Non-blocking; result via `on_state` |
| app_session → Agora | `app_agora_leave(h)`, `app_agora_set_mic_muted(h, bool)` | Non-blocking |
| Agora → app_session | `on_state(IDLE/JOINING/JOINED/FAILED, reason, ctx)` | Agora task; must not block |
| Agora → app_session | `on_remote_speaking(bool, ctx)` | Drives `SPEAKING` |

`app_agora_join_params_t`: `app_id` (< 64 B), `channel` (< 64 B), `token` (< 512 B), `uid` (u32).

## app_backend (backend, device side)

Header: [`projects/parc/components/app_backend/include/app_backend.h`](../../projects/parc/components/app_backend/include/app_backend.h)

| API | Notes |
| --- | --- |
| `app_backend_create(&config, &h)` | `base_url`, `device_id`; no I/O |
| `app_backend_start_session(h, &session)` | **Blocking** HTTP, ≤ 10 s; worker task only |
| `app_backend_stop_session(h, session_id)` | **Blocking** HTTP |

## HTTP API (backend)

Server: [`backend/`](../../backend). Live docs at `http://<host>:8000/docs` when running.
JSON, UTF-8. Base path `/api/v1`.

### `POST /api/v1/sessions`

Request:

```json
{"device_id": "parc-dev-1"}
```

`201 Created`:

```json
{
  "session_id": "mock-1",
  "app_id": "mock-app-id",
  "channel": "mock-channel-1",
  "token": "mock-token",
  "uid": 1001
}
```

Field limits match the device structs: `session_id`, `app_id`, `channel` < 64 bytes;
`token` < 512 bytes; `uid` 1..2³²-1. Errors: `422` bad request, `5xx` backend/Agora failure
(the device shows `ERROR`).

### `DELETE /api/v1/sessions/{session_id}`

`204 No Content` on success, `404` if unknown. Stops the AI agent.

### `GET /health`

`200 {"status": "ok", "mode": "mock" | "agora"}`.

Not needed for the hackathon: device auth, HTTPS.
