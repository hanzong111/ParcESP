# app_session — device glue (Backend part)

**Owner:** backend. The only component that knows the UI, the backend client, the camera
and Agora; this is where the parts are joined.

```
app_ui    --on_action / on_override-->  [queue] --> worker task --> app_camera (photo)
app_agora --on_state----------------->  [queue]          |      --> app_backend (HTTP)
                                                         └-------> app_ui_show(view)
                                                         └-------> app_agora_join (voice)
```

- **One worker task** (8 KB stack) owns all state; callbacks only enqueue, so no locks.
- **Polling:** `GET /state` every 1 s (3 s while offline); redraws only when `version`
  changes. Every action also returns fresh state and redraws at once.
- **Actions:** `SCAN_LABEL` → label photo → `/label`; `INSPECT` → parcel photo → `/inspect`;
  `NEXT`/`REPEAT`/`ABORT` → `/next` etc.; PIN → `/override`. One photo action at a time.
  The template's single button (`TALK_START`) does the obvious next step for the stage.
- **Device-side problems** (camera failed, server unreachable, 409) show as an alert with
  code `"device"`; the backend's own alerts (cancelled, mismatch, …) pass through.
- **Voice:** after the first good state, gets join params from `/voice` and joins the
  station's long-lived Agora channel; on failure it leaves and retries every 10 s.
  Camera and voice are optional: without them the flow still runs by screen.
- Lives until reboot; there is no destroy.

Configuration (`backend_base_url`, `station_id`) comes from `main` via
`idf.py menuconfig` → **ParcESP**.
