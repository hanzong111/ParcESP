"""Repeatable demo order ("rollover").

One printed label, DEMO_LABEL, stands for "the demo order". At stage 1 each scan of it
starts a FRESH order, ORD-2000, ORD-2001, ORD-2002, ... (same lines), so the demo can be
run again and again and every run is its own parcel on the dashboard. At stage 4 the same
label matches whichever demo order is in the box. Turn off with DEMO_ROLLOVER=false.
"""
from __future__ import annotations

import re

from .db import Database, Order

DEMO_LABEL = "ORD-2000"
DEMO_LINES = [("MUG-RED", 1), ("PEN-BLK", 2), ("NB-A5", 1)]
DEMO_ID_RE = re.compile(r"^ORD-2\d{3}$")       # ORD-2000 .. ORD-2999


def is_demo_order(order_id: str | None) -> bool:
    return bool(order_id and DEMO_ID_RE.match(order_id))


def order_for_demo_scan(db: Database) -> Order:
    """The open demo order nobody has started, or a new one with the next number."""
    demo_ids = sorted(i for i in db.order_ids() if is_demo_order(i))
    for order_id in demo_ids:
        order = db.order(order_id)
        if order.status == "open" and not db.has_any_session(order_id):
            return order
    next_number = int(demo_ids[-1][4:]) + 1 if demo_ids else int(DEMO_LABEL[4:])
    new_id = f"ORD-{next_number}"
    db.add_order(new_id, DEMO_LINES)
    return db.order(new_id)
