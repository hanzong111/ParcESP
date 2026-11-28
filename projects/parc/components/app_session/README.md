# app_session — glue (Backend part)

**Owner:** backend. The only component that depends on all three parts; this
is where the parts are "joined together".

```
app_ui  --on_action-->  [queue] --> worker task --> app_backend (HTTP, blocking)
                                       |        --> app_agora (join/leave)
app_agora --on_state--> [queue] ------/
worker task --> app_ui_set_status()/set_message()
```

- All callbacks from other parts only enqueue an event; the single worker task owns all
  session state, so no locks are needed.
- The flow: `TALK_START` → `CONNECTING` → backend `start_session` → Agora `join` →
  `JOINED` → `LISTENING` (→ `SPEAKING` while the agent talks). `TALK_STOP` → leave →
  backend `stop_session` → `IDLE`. Any failure → `ERROR` + message, resources released.
- Lives until reboot; there is no destroy.

Configuration (`backend_base_url`, `device_id`) is passed in from `main`. Today these
are placeholders; see TODO in [docs/parc/backend.md](../../../../docs/parc/backend.md).
