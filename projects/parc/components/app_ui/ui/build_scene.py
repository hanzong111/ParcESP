#!/usr/bin/env python3
"""Generate ui/main.json, the ParcESP 480x480 GSP scene.

The scene is long and repetitive (item rows, buttons), so it is written as code.
Edit this file, then regenerate:

    python3 projects/parc/components/app_ui/ui/build_scene.py

Coordinates below are absolute screen pixels; they are converted to parent-relative
coordinates on output. Every name used by app_ui C code is listed in pack_view.c.
Safe area: the panel has R60 rounded corners, so keep controls >= 40 px from the
left/right edges near the top and bottom.
"""
from __future__ import annotations

import json
from pathlib import Path

W = H = 480

# ---- palette (ParcESP brand) ----
BG = "#151F28"
CARD = "#1E2A35"
CARD2 = "#24313D"
LINE = "#2E3C49"
TEXT = "#FFFFFF"
MUTED = "#8FA3B3"
MINT = "#65D4B3"
GREEN = "#4CDB89"
RED = "#FF7188"
AMBER = "#FFC15E"
DARK = "#0E151C"

REG = "fonts/DejaVuSans.ttf"
BOLD = "fonts/DejaVuSans-Bold.ttf"
CHARSET = (
    "".join(chr(c) for c in range(0x20, 0x7F))
    + "·•✓✕×→←…–—●○◉▤"
)

MAX_LINES = 4

objects: list[dict] = []
abs_pos: dict[str, tuple[int, int]] = {}


def add(kind: str, x: int, y: int, w: int, h: int, *, name: str | None = None,
        parent: str | None = None, **props) -> str | None:
    """Append an object. x/y are absolute; converted to parent-relative."""
    obj: dict = {"type": kind}
    px, py = abs_pos[parent] if parent else (0, 0)
    if parent:
        obj["parent_name"] = parent
    else:
        obj["parent"] = -1
    obj.update({"x": x - px, "y": y - py, "w": w, "h": h})
    if name:
        obj["name"] = name
        abs_pos[name] = (x, y)
    obj.update(props)
    objects.append(obj)
    return name


def box(name, x, y, w, h, parent=None, **props):
    return add("container", x, y, w, h, name=name, parent=parent, **props)


def group(name, x, y, w, h, parent=None, hidden=True, **props):
    """Container whose visibility C code controls."""
    return add("container", x, y, w, h, name=name, parent=parent, hidden=hidden,
               bind=name, bind_target="visible", **props)


def swatch(name, x, y, w, h, color, parent=None, radius=8, **props):
    """Container whose background colour C code controls."""
    return add("container", x, y, w, h, name=name, parent=parent, bg_color=color,
               radius=radius, bind=name, bind_target="color", **props)


def text(x, y, w, h, value, *, parent=None, name=None, size=18, color=TEXT,
         bold=False, align="left", dynamic=False, **props):
    p = {"text": value, "font_size": size, "fg_color": color, "text_align": align}
    if bold:
        p["font"] = BOLD
    if dynamic:
        p["bind"] = name
        p["overflow"] = props.pop("overflow", "ellipsis")
    p.update(props)
    return add("label", x, y, w, h, name=name, parent=parent, **p)


def dyn(name, x, y, w, h, value="", **kw):
    return text(x, y, w, h, value, name=name, dynamic=True, **kw)


def button(name, x, y, w, h, label, *, parent=None, primary=True, callback=None,
           dynamic_text=False, size=20):
    p = {
        "text": label,
        "font_size": size,
        "font": BOLD,
        "fg_color": DARK if primary else TEXT,
        "bg_color": MINT if primary else CARD2,
        "radius": 16,
        "callback": callback or name,
        "text_align": "center",
    }
    if dynamic_text:
        p["bind"] = name
        p["bind_target"] = "text"
    return add("button", x, y, w, h, name=name, parent=parent, **p)


# ====================================================================
# Shared header: brand, step label, step segments, voice chip
# ====================================================================
text(44, 22, 70, 32, "Parc", size=26, bold=True)
text(108, 22, 70, 32, "ESP", size=26, bold=True, color=MINT)
dyn("hdr_step", 44, 54, 260, 22, "Step 1 of 5 · Identify order", size=15, color=MUTED)

# Voice chip (existing TALK_START/STOP contract): tap toggles the voice session.
swatch("voice_chip", 316, 24, 124, 40, CARD2, radius=20, callback="talk")
dyn("voice_txt", 316, 24, 124, 40, "● Voice", size=15, align="center", bold=True,
    overflow="clip")

# Simulator-only entry (hidden on the device unless app_ui_sim_attach is called).
group("sim_pill_w", 236, 28, 70, 32)
box("sim_pill", 236, 28, 70, 32, parent="sim_pill_w", bg_color="#3A2E12", radius=16,
    border_color=AMBER, border_width=1, callback="sim_open")
text(236, 28, 70, 32, "SIM", parent="sim_pill_w", size=14, bold=True, color=AMBER,
     align="center")

for i in range(5):
    swatch(f"seg_{i}", 40 + i * 82, 84, 72, 6, LINE, radius=3)

# Page geometry
PY = 100  # first content row


# ====================================================================
# Page: status (generic hero screen used by many states)
# ====================================================================
group("pg_status", 0, 96, 480, 384)
group("st_icon", 190, 112, 100, 100, parent="pg_status", hidden=False)
swatch("st_circle", 190, 112, 100, 100, MINT, parent="st_icon", radius=50)
dyn("st_glyph", 190, 112, 100, 100, "✓", parent="st_icon", size=46, bold=True,
    color=DARK, align="center", overflow="clip")
add("spinner", 194, 116, 92, 92, name="st_spin", parent="pg_status", fg_color=MINT,
    hidden=True, bind="st_spin", bind_target="visible")
dyn("st_title", 40, 226, 400, 40, "Ready to scan", parent="pg_status", size=30,
    bold=True, align="center")
# Runtime text is single-line: the detail is two labels (C splits on '\n').
dyn("st_detail", 40, 268, 400, 24, "", parent="pg_status", size=17, color=MUTED,
    align="center")
dyn("st_detail2", 40, 292, 400, 24, "", parent="pg_status", size=17, color=MUTED,
    align="center")
group("st_card", 40, 324, 400, 62, parent="pg_status", bg_color=CARD, radius=14)
dyn("st_card_l1", 56, 330, 368, 26, "", parent="st_card", size=18, bold=True)
dyn("st_card_l2", 56, 356, 368, 22, "", parent="st_card", size=15, color=MUTED)
group("st_full_w", 40, 396, 400, 60, parent="pg_status")
button("st_full", 40, 396, 400, 60, "Scan label", parent="st_full_w",
       dynamic_text=True)
group("st_pair_w", 40, 396, 400, 60, parent="pg_status")
button("st_left", 40, 396, 150, 60, "Cancel", parent="st_pair_w", primary=False,
       dynamic_text=True)
button("st_right", 198, 396, 242, 60, "Continue", parent="st_pair_w",
       dynamic_text=True)


# ====================================================================
# Page: order identified (stage 1 result)
# ====================================================================
group("pg_order", 0, 96, 480, 384)
text(40, 102, 200, 20, "ORDER IDENTIFIED", parent="pg_order", size=13, bold=True,
     color=MINT)
dyn("or_id", 40, 122, 270, 36, "", parent="pg_order", size=28, bold=True)
swatch("or_plat", 316, 124, 124, 32, MINT, parent="pg_order", radius=16)
dyn("or_plat_txt", 316, 124, 124, 32, "", parent="or_plat", size=15, bold=True,
    color=DARK, align="center")
dyn("or_meta", 40, 162, 400, 22, "", parent="pg_order", size=16, color=MUTED)
for i in range(MAX_LINES):
    y = 192 + i * 50
    r = f"or_r{i}"
    group(r, 40, y, 400, 46, parent="pg_order", bg_color=CARD, radius=12)
    swatch(f"{r}_tile", 46, y + 5, 36, 36, MINT, parent=r, radius=8)
    dyn(f"{r}_ini", 46, y + 5, 36, 36, "", parent=f"{r}_tile", size=14, bold=True,
        color=DARK, align="center", overflow="clip")
    dyn(f"{r}_name", 92, y + 3, 270, 22, "", parent=r, size=16, bold=True)
    dyn(f"{r}_var", 92, y + 25, 270, 18, "", parent=r, size=13, color=MUTED)
    dyn(f"{r}_qty", 362, y, 70, 46, "", parent=r, size=20, bold=True, color=MINT,
        align="right", overflow="clip")
button("or_cancel", 40, 396, 130, 60, "Cancel", parent="pg_order", primary=False)
button("or_start", 178, 396, 262, 60, "Start packing →", parent="pg_order")


# ====================================================================
# Page: AI-guided packing (stage 2)
# ====================================================================
group("pg_pack", 0, 96, 480, 384)
dyn("pk_pos", 40, 102, 180, 22, "", parent="pg_pack", size=15, bold=True, color=MINT)
dyn("pk_order", 220, 102, 220, 22, "", parent="pg_pack", size=15, color=MUTED,
    align="right")
box("pk_card", 40, 130, 400, 152, parent="pg_pack", bg_color=CARD, radius=18)
swatch("pk_tile", 56, 146, 88, 88, MINT, parent="pk_card", radius=16)
dyn("pk_ini", 56, 146, 88, 88, "", parent="pk_tile", size=30, bold=True, color=DARK,
    align="center", overflow="clip")
dyn("pk_name", 160, 148, 268, 30, "", parent="pk_card", size=22, bold=True)
dyn("pk_var", 160, 180, 268, 22, "", parent="pk_card", size=16, color=MUTED)
dyn("pk_sku", 160, 206, 268, 20, "", parent="pk_card", size=13, color=MUTED)
dyn("pk_pick", 56, 244, 372, 28, "", parent="pk_card", size=18, bold=True,
    color=MINT)
dyn("pk_count", 40, 290, 100, 52, "× 1", parent="pg_pack", size=40, bold=True,
    overflow="clip")
dyn("pk_units", 140, 302, 300, 36, "units to pack", parent="pg_pack", size=17,
    color=MUTED)
add("progress", 40, 350, 400, 10, name="pk_prog", parent="pg_pack", min=0, max=100,
    value=0, fg_color=MINT, bg_color=LINE, radius=5)
dyn("pk_hint", 40, 364, 400, 26, "", parent="pg_pack", size=15, color=MUTED)
button("pk_repeat", 40, 396, 130, 60, "Repeat", parent="pg_pack", primary=False)
button("pk_next", 178, 396, 262, 60, "Next item →", parent="pg_pack",
       dynamic_text=True)


# ====================================================================
# Page: supervisor PIN pad (override a failed inspection)
# ====================================================================
group("pg_pin", 0, 96, 480, 384)
text(40, 104, 280, 34, "Supervisor PIN", parent="pg_pin", size=24, bold=True)
button("pin_cancel", 340, 100, 100, 44, "Cancel", parent="pg_pin", primary=False,
       size=16)
dyn("pin_dots", 40, 146, 400, 40, "", parent="pg_pin", size=28, bold=True,
    align="center", color=MINT)
dyn("pin_err", 40, 186, 400, 24, "", parent="pg_pin", size=15, color=RED,
    align="center")
KEYS = ["1", "2", "3", "4", "5", "6", "7", "8", "9", "←", "0", "OK"]
for k, label in enumerate(KEYS):
    col, row = k % 3, k // 3
    kx, ky = 64 + col * 122, 214 + row * 64
    name = {"←": "pin_back", "OK": "pin_ok"}.get(label, f"pin_{label}")
    button(name, kx, ky, 112, 56, label, parent="pg_pin", primary=(label == "OK"),
           size=24)


# ====================================================================
# Page: AI vision QA result (stage 3)
# ====================================================================
group("pg_qa", 0, 96, 480, 384)
swatch("qa_banner", 40, 100, 400, 68, GREEN, parent="pg_qa", radius=16)
dyn("qa_glyph", 48, 100, 48, 68, "✓", parent="qa_banner", size=32, bold=True,
    color=DARK, align="center", overflow="clip")
dyn("qa_title", 100, 106, 330, 30, "", parent="qa_banner", size=22, bold=True,
    color=DARK)
dyn("qa_sub", 100, 136, 330, 24, "", parent="qa_banner", size=15, color=DARK)
text(52, 176, 180, 20, "ITEM", parent="pg_qa", size=12, bold=True, color=MUTED)
text(268, 176, 70, 20, "EXPECT", parent="pg_qa", size=12, bold=True, color=MUTED,
     align="center")
text(338, 176, 70, 20, "SEEN", parent="pg_qa", size=12, bold=True, color=MUTED,
     align="center")
for i in range(MAX_LINES):
    y = 198 + i * 40
    r = f"qa_r{i}"
    group(r, 40, y, 400, 36, parent="pg_qa", bg_color=CARD, radius=10)
    dyn(f"{r}_name", 52, y, 214, 36, "", parent=r, size=15)
    dyn(f"{r}_exp", 268, y, 70, 36, "", parent=r, size=17, align="center",
        overflow="clip")
    dyn(f"{r}_det", 338, y, 70, 36, "", parent=r, size=17, bold=True, align="center",
        overflow="clip")
    swatch(f"{r}_mark", 410, y + 7, 22, 22, GREEN, parent=r, radius=11)
    dyn(f"{r}_mk", 410, y + 7, 22, 22, "✓", parent=f"{r}_mark", size=13, bold=True,
        color=DARK, align="center", overflow="clip")
dyn("qa_fix", 40, 358, 400, 34, "", parent="pg_qa", size=15, overflow="clip")
group("qa_left_w", 40, 396, 160, 60, parent="pg_qa", hidden=False)
button("qa_left", 40, 396, 160, 60, "Supervisor PIN", parent="qa_left_w",
       primary=False, dynamic_text=True, size=17)
button("qa_right", 208, 396, 232, 60, "Continue", parent="pg_qa", dynamic_text=True,
       size=18)


# ====================================================================
# Page: record and report (stage 5)
# ====================================================================
group("pg_done", 0, 96, 480, 384)
swatch("dn_banner", 40, 100, 400, 68, GREEN, parent="pg_done", radius=16)
text(48, 100, 48, 68, "✓", parent="dn_banner", size=32, bold=True, color=DARK,
     align="center")
dyn("dn_title", 100, 106, 330, 30, "Order complete", parent="dn_banner", size=22,
    bold=True, color=DARK)
dyn("dn_sub", 100, 136, 330, 24, "", parent="dn_banner", size=15, color=DARK)
text(52, 176, 260, 20, "VERIFIED QUANTITIES", parent="pg_done", size=12, bold=True,
     color=MUTED)
for i in range(MAX_LINES):
    y = 198 + i * 40
    r = f"dn_r{i}"
    group(r, 40, y, 400, 36, parent="pg_done", bg_color=CARD, radius=10)
    dyn(f"{r}_name", 52, y, 290, 36, "", parent=r, size=15)
    dyn(f"{r}_qty", 340, y, 88, 36, "", parent=r, size=17, bold=True,
        align="right", overflow="clip")
dyn("dn_stats", 40, 358, 400, 34, "", parent="pg_done", size=15, color=MUTED,
    overflow="clip")
button("dn_next", 40, 396, 400, 60, "Next order →", parent="pg_done")


# ====================================================================
# Toast: free-text line from app_ui_set_message() (voice session status)
# ====================================================================
group("toast", 40, 338, 400, 50, bg_color="#0B1117", radius=14, border_color=MINT,
      border_width=1)
dyn("toast_txt", 52, 338, 376, 50, "", parent="toast", size=15, align="center")


# ====================================================================
# Simulator controls sheet (never shown on the device)
# ====================================================================
group("sim_sheet", 0, 0, 480, 480, bg_color="#0B1117", callback="sim_sheet_bg")
text(44, 30, 300, 32, "Simulator controls", parent="sim_sheet", size=22, bold=True,
     color=AMBER)
text(44, 60, 300, 20, "Fake backend · supervisor PIN 0000", parent="sim_sheet",
     size=13, color=MUTED)
button("sim_close", 352, 30, 88, 44, "Close", parent="sim_sheet", primary=False,
       size=16)

SIM_ROWS = [
    ("Label photo · stage 1", "sim_lbl", ["Valid", "Blurry", "Unknown", "Cancelled",
                                          "Duplicate"]),
    ("Vision result", "sim_qa", ["Pass", "Missing", "Wrong", "Extra", "Unsure"]),
    ("Label photo · stage 4", "sim_seal", ["Match", "Mismatch", "Cancelled"]),
    ("Next request fails", "sim_fail", ["No", "Vision error", "Network error"]),
]
for row, (title, key, options) in enumerate(SIM_ROWS):
    y = 90 + row * 74
    text(44, y, 300, 20, title.upper(), parent="sim_sheet", size=12, bold=True,
         color=MUTED)
    n = len(options)
    gap = 7
    bw = (396 - gap * (n - 1)) // n
    for j, opt in enumerate(options):
        bx = 44 + j * (bw + gap)
        name = f"{key}_{j}"
        add("button", bx, y + 22, bw, 44, name=name, parent="sim_sheet",
            text=opt, font_size=14, font=BOLD, fg_color=TEXT, bg_color=CARD2,
            radius=12, callback=name, text_align="center", bind=name,
            bind_target="color")

scene = {
    "screen": "parc",
    "w": W,
    "h": H,
    "screen_bg": BG,
    "font": REG,
    "default_font_size": 18,
    "font_charset": CHARSET,
    "swipe": False,
    "objects": objects,
}

out = Path(__file__).with_name("main.json")
out.write_text(json.dumps(scene, indent=1, ensure_ascii=False) + "\n", encoding="utf-8")
print(f"wrote {out} ({len(objects)} objects)")
