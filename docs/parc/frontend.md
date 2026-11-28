# Frontend guide

**You own:** `projects/parc/components/app_ui/` — the screen (480×480 GSP
scene in `ui/`), fonts, and `app_ui.c`.
**Your contract:** [interfaces.md § app_ui](interfaces.md#app_ui-frontend).

## Loop

```sh
. ~/esp/esp-idf/export.sh
python mosaico.py project sim --project projects/parc --interactive   # open the printed URL
```

Edit `ui/main.json` and `app_ui.c`, stop the sim (Ctrl+C), run it again. You need no
board, no backend and no Agora: `host/platform_pc.c` fakes the session — the template
button toggles `LISTENING` ↔ `IDLE`. Change it to fake `CONNECTING`, `SPEAKING`, `ERROR`.

## Tasks

1. Design a screen state for each status: `IDLE`, `CONNECTING`, `LISTENING`,
   `SPEAKING`, `ERROR`, plus a message line.
2. Replace the template scene and button; the talk control calls `emit_talk_toggle()`
   (or emits `TALK_START` / `TALK_STOP` directly).
3. Implement `app_ui_set_status()` / `app_ui_set_message()` using the generated
   `gsp_<scene>_<element>_set_*()` setters only (they are safe from any task).

## Rules

- Don't include Agora, backend or session headers in `app_ui`.
- `on_action` runs on the render task: never block in it.
- UI skills for coding agents: [.agents/skills/mosaico-ui](../../.agents/skills/mosaico-ui/SKILL.md),
  [.agents/skills/gsp-sim](../../.agents/skills/gsp-sim/SKILL.md).
