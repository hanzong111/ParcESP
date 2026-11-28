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
# Text stops at x 368: the mini Buzz sits at the banner's right end.
dyn("dn_title", 100, 106, 268, 30, "Order complete", parent="dn_banner", size=22,
    bold=True, color=DARK)
dyn("dn_sub", 100, 136, 268, 24, "", parent="dn_banner", size=15, color=DARK)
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
# Buzz: robotic bee mascot (purely decorative; see src/buzz.c)
# Built from rounded rectangles and glyphs: no bitmaps, a few KB in the bundle.
# The visor face, glow pods and extras change with the UI state; float, wing
# flaps and the scan line are framework-run property animations.
# ====================================================================
BZ_YELLOW = "#FFC542"
BZ_NAVY = "#1C2330"
BZ_MINT = "#65D6BD"
BZ_WING = "#BFEFF8"
BZ_CREAM = "#FFF2E5"
BZ_PINK = "#FF8FA3"
# Navy parts sit on the navy screen background: a 1 px light edge keeps them visible.
BZ_EDGE = "#8FA3B3"
BZ_STALK = "#4A5866"
BZ_FLOAT = 4   # px up/down


def buzz(p, bx, by, s, parent, extras):
    """Buzz in a 100*s square at absolute (bx, by)."""
    def S(v):
        """Scaled size (never below 1 px)."""
        return max(1, round(v * s))

    def P(v):
        """Scaled position offset; may be negative (wings and extras overhang the box)."""
        return round(v * s)

    def at(x, y, w, h):
        return bx + P(x), by + P(y), S(w), S(h)

    def F(v):
        """Font size: reuse sizes the scene already bakes (>= 12) so Buzz adds no fonts."""
        return max(12, S(v))

    # Root: its y floats (dynamic, relative to the parent page/banner).
    px, py = abs_pos[parent]
    objects.append({
        "type": "container", "parent_name": parent, "name": p,
        "x": bx - px,
        "y": {"default": by - py, "min": by - py - BZ_FLOAT, "max": by - py + BZ_FLOAT},
        "w": S(100), "h": S(100),
    })
    abs_pos[p] = (bx, by)

    # Wings (behind everything); their height flaps.
    for side, wx in (("wl", -12), ("wr", 78)):
        x, y, w, h = at(wx, 46, 34, 24)
        objects.append({
            "type": "container", "parent_name": p, "name": f"{p}_{side}",
            "x": x - bx, "y": y - by, "w": w,
            "h": {"default": h, "min": S(12), "max": h},
            "radius": S(12), "bg_color": BZ_WING, "bg_opacity": 210, "opacity": 255,
        })
    # Antennae: dark stalks, yellow tips.
    for ax in (32, 65):
        box(None, *at(ax, 4, 3, 16), parent=p, bg_color=BZ_STALK)
        box(None, *at(ax - 5, 0, 12, 12), parent=p, bg_color=BZ_YELLOW, radius=S(6))
    # Body with the cream box badge, and dark hands.
    box(None, *at(32, 70, 36, 26), parent=p, bg_color=BZ_YELLOW, radius=S(13))
    box(None, *at(44, 77, 12, 11), parent=p, bg_color=BZ_CREAM, radius=S(3),
        border_color=BZ_NAVY, border_width=1)
    # Head, headphone pods (their glow follows the mood) and the visor.
    box(None, *at(12, 14, 76, 62), parent=p, bg_color=BZ_YELLOW, radius=S(30))
    for side, ox in (("gl", 6), ("gr", 82)):
        box(None, *at(ox, 32, 12, 26), parent=p, bg_color=BZ_NAVY, radius=S(6),
            border_color=BZ_EDGE, border_width=1)
        swatch(f"{p}_{side}", *at(ox + 3, 38, 6, 14), BZ_MINT, parent=p, radius=S(3))
    # Hands in front of the head, hugging the body like the reference.
    for hx in (24, 63):
        box(None, *at(hx, 76, 13, 13), parent=p, bg_color=BZ_NAVY, radius=S(7),
            border_color=BZ_EDGE, border_width=1)
    box(f"{p}_visor", *at(22, 24, 56, 40), parent=p, bg_color=BZ_NAVY,
        radius=S(16), clip_children=True)
    # Scan line sweeping across the visor (scanning state).
    vx, vy = abs_pos[f"{p}_visor"]
    objects.append({
        "type": "container", "parent_name": f"{p}_visor", "name": f"{p}_scan",
        "x": {"default": S(4), "min": S(4), "max": S(49)}, "y": S(5),
        "w": S(3), "h": S(30), "bg_color": BZ_MINT, "hidden": True,
        "bind": f"{p}_scan", "bind_target": "visible",
    })
    # LED face: eyes and mouth are glyphs, so one label each covers every mood.
    for cx in (26, 68):
        box(None, *at(cx, 49, 6, 4), parent=p, bg_color=BZ_PINK, radius=S(2))
    dyn(f"{p}_eyes", *at(22, 28, 56, 20), "^  ^", parent=p, size=F(16), bold=True,
        color=BZ_MINT, align="center", overflow="clip")
    # The curved-mouth glyphs live only in this label's font (not the scene charset).
    dyn(f"{p}_mouth", *at(22, 46, 56, 14), "◡", parent=p, size=F(13), bold=True,
        color=BZ_PINK, align="center", overflow="clip", font_charset="◡◠")
    # Mood extras around the head.
    group(f"{p}_spk", *at(-6, 2, 112, 40), parent=p)
    text(*at(-6, 14, 14, 16), "✦", parent=f"{p}_spk", size=F(14), bold=True,
         color=BZ_YELLOW)
    text(*at(92, 2, 14, 16), "✦", parent=f"{p}_spk", size=F(12), bold=True,
         color=BZ_MINT)
    if not extras:
        return
    group(f"{p}_bub", *at(72, -6, 30, 18), parent=p, bg_color="#FFFFFF", radius=S(9))
    text(*at(72, -6, 30, 18), "•••", parent=f"{p}_bub", size=F(10), bold=True,
         color=BZ_NAVY, align="center")
    text(*at(84, -2, 20, 18), "z", parent=p, name=f"{p}_z", size=F(15), bold=True,
         color=BZ_MINT, hidden=True, bind=f"{p}_z", bind_target="visible")
    text(*at(-4, 0, 22, 22), "!!", parent=p, name=f"{p}_alert", size=F(17), bold=True,
         color=RED, hidden=True, bind=f"{p}_alert", bind_target="visible")
    text(*at(94, 34, 22, 22), ")))", parent=p, name=f"{p}_wave", size=F(12),
         bold=True, color=BZ_MINT, hidden=True, bind=f"{p}_wave",
         bind_target="visible")


# Status screens: right of the status icon (x 190–290), above the title (y 226).
buzz("bz", 318, 110, 1.0, "pg_status", extras=True)
# Order complete: right end of the banner (text stops at x 368).
buzz("bm", 374, 104, 0.6, "dn_banner", extras=False)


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
