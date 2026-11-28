# Frontend guide

**You own:** `projects/parc/components/app_ui/` (the 480×480 device screen and its
simulator adapter in `host/`) and `frontend/` (the Next.js web station).
**Your contract:** [interfaces.md § app_ui](interfaces.md#app_ui-frontend). The backend's
[HTTP API](interfaces.md#http-api-backend) is the source of truth for the workflow.

## Loop (device screen)

```sh
. ~/esp/esp-idf/export.sh
python mosaico.py project sim --project projects/parc --interactive   # open the printed URL
projects/parc/components/app_ui/test/run_tests.sh                       # screen-model tests
```

Edit, stop the sim (Ctrl+C), run it again. No board, backend or Agora needed:
`host/sim_backend.c` is an in-process copy of the backend station rules
(`backend/app/workflow.py`, seed orders ORD-1001…1004) and `host/platform_pc.c` plays
app_session (delays, requests, state pushes).

Tap the amber **SIM** pill to pick the next outcome: stage-1 label (valid / blurry /
unknown / cancelled / duplicate), vision result (pass / missing / wrong / extra / unsure),
stage-4 label (match / mismatch / cancelled), or make the next request fail (vision error,
network error). Choices go back to the happy path after one use. Supervisor PIN: `0000`.

## Screens

| Stage | Screens |
| --- | --- |
| 1 Identify order | Connecting · Scan shipping label · Reading label · Unreadable / unknown / cancelled / duplicate · Order identified (items, quantities) |
| 2 AI-guided packing | One item at a time (tile, name, variant, SKU, quantity, progress) with Repeat / Next · All items packed |
| 3 AI vision inspection | AI is analysing · QA passed · QA failed (missing / wrong / extra, expected vs seen, fix) · Not sure · manual review · Supervisor PIN pad (wrong PIN shown) · Inspection didn't run |
| 4 Final parcel check | Ready to seal (QA result or supervisor override) · Checking label · Mismatch / cancelled / duplicate |
| 5 Record and report | Order complete (verified quantities, time, attempts) or Recorded · override · Next order |

## Code map

| Path | Role |
| --- | --- |
| `ui/build_scene.py` → `ui/main.json` | Scene generator. **Edit the .py, then run it**; don't hand-edit main.json |
| `src/station_model.c` | Pure C: which screen for a backend state + screen-only state (pending request, overview, PIN, summary) |
| `src/station_view.c` | Draws the model with generated `gsp_parc_*` setters only |
| `app_ui.c` | Controller: latest-state mailbox, 50 ms pump, touch mapping, voice chip, toast |
| `include/app_ui_station.h` | Contract with app_session |
| `host/` | Simulator only: fake backend station + app_session stand-in |
| `test/` | Host unit tests for the screen model |

Design: navy `#151F28`, mint `#65D4B3`, green `#4CDB89`, red `#FF7188`, amber `#FFC15E`;
DejaVu Sans. Product tiles show initials on a colour per SKU; drawing `image_url`
pictures on the device is a later step.

## Buzz, the mascot (decoration only)

Buzz, the robotic bee, is drawn from rounded rectangles and glyphs in
`ui/build_scene.py` (`buzz()`), about 13 KB of the bundle with no bitmaps and no extra
fonts. `src/buzz.c` sets the expression; `sv_buzz_pick()` in `src/station_view.c` maps
screens to moods. Floating, wing flaps and the scan line are GSP property animations
(paused while hidden); only blinking is timed in C.

| Screen | Buzz |
| --- | --- |
| Connecting | sleepy (– –, "z") |
| Scan shipping label | idle (^ ^, smile, blinks) |
| Reading label | scanning ([ ||| ] with a moving scan line) |
| Analysing / checking | thinking (• •, "…" bubble, amber pods) |
| All items packed / Ready to seal | happy (^ ^, sparkles, green pods) |
| Cancelled / duplicate | worried (● ●, "o", amber pods) |
| Unknown / unreadable / mismatch / vision error | error (● ●, frown, red "!!", red pods) |
| Order complete | small Buzz celebrating (> <) in the banner |
| Voice speaking (on idle) | ● ● with sound waves |

Order, packing, QA and PIN screens have no Buzz, so product details, quantities and
buttons keep their full space.

## Rules

- Don't include Agora, backend or session headers in `app_ui`.
- Callbacks run on the render task: never block in them.
- Runtime text is single-line (~42 characters at 17 px); long backend messages are wrapped
  over two lines by the view.
- UI skills for coding agents: [.agents/skills/mosaico-ui](../../.agents/skills/mosaico-ui/SKILL.md),
  [.agents/skills/gsp-sim](../../.agents/skills/gsp-sim/SKILL.md).

## Waiting on backend (app_session / app_backend)

On the device the screen shows "Connecting" until app_session polls
`GET /stations/{id}/state`, fills `app_ui_station_t`, calls
`app_ui_station_set_state()` and handles the `APP_UI_REQ_*` requests (camera photos,
POSTs). Taps before that show "Not connected to the packing server."
