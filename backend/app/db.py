"""SQLite storage (Stage 5 "central database"). All SQL lives here so it can be swapped
for Postgres/Supabase later without touching the workflow."""
from __future__ import annotations

import json
import sqlite3
import threading
import time
from dataclasses import dataclass
from pathlib import Path

SCHEMA = """
CREATE TABLE IF NOT EXISTS products (
    sku TEXT PRIMARY KEY,
    name TEXT NOT NULL,
    variant TEXT NOT NULL DEFAULT '',
    image_path TEXT            -- reference photo, relative to data_dir
);
CREATE TABLE IF NOT EXISTS orders (
    id TEXT PRIMARY KEY,
    status TEXT NOT NULL CHECK (status IN ('open', 'cancelled', 'packed'))
);
CREATE TABLE IF NOT EXISTS order_lines (
    order_id TEXT NOT NULL REFERENCES orders(id),
    position INTEGER NOT NULL,
    sku TEXT NOT NULL REFERENCES products(sku),
    qty INTEGER NOT NULL CHECK (qty > 0),
    PRIMARY KEY (order_id, position)
);
CREATE TABLE IF NOT EXISTS packing_sessions (
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    station_id TEXT NOT NULL,
    order_id TEXT NOT NULL REFERENCES orders(id),
    packer TEXT NOT NULL DEFAULT '',
    stage TEXT NOT NULL,
    status TEXT NOT NULL CHECK (status IN ('in_progress', 'completed', 'aborted')),
    started_at REAL NOT NULL,
    ended_at REAL,
    note TEXT
);
CREATE TABLE IF NOT EXISTS photos (
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    session_id INTEGER REFERENCES packing_sessions(id),  -- NULL for unmatched label scans
    station_id TEXT NOT NULL,
    stage TEXT NOT NULL,
    path TEXT NOT NULL,
    taken_at REAL NOT NULL
);
CREATE TABLE IF NOT EXISTS inspections (
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    session_id INTEGER NOT NULL REFERENCES packing_sessions(id),
    attempt INTEGER NOT NULL,
    verdict TEXT NOT NULL CHECK (verdict IN ('pass', 'fail')),
    confidence REAL NOT NULL,
    result_json TEXT NOT NULL,
    overridden INTEGER NOT NULL DEFAULT 0,
    created_at REAL NOT NULL
);
CREATE TABLE IF NOT EXISTS stations (        -- per-station settings that survive restarts
    station_id TEXT PRIMARY KEY,
    packer TEXT NOT NULL
);
CREATE TABLE IF NOT EXISTS alerts (          -- exceptions: cancelled, duplicate, mismatch, ...
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    station_id TEXT NOT NULL,
    session_id INTEGER REFERENCES packing_sessions(id),
    order_id TEXT,
    code TEXT NOT NULL,
    message TEXT NOT NULL,
    created_at REAL NOT NULL
);
"""


@dataclass(frozen=True)
class Product:
    sku: str
    name: str
    variant: str
    image_path: str | None


@dataclass(frozen=True)
class OrderLine:
    sku: str
    qty: int
    product: Product


@dataclass(frozen=True)
class Order:
    id: str
    status: str
    lines: tuple[OrderLine, ...]


class Database:
    def __init__(self, data_dir: Path) -> None:
        self.data_dir = data_dir
        data_dir.mkdir(parents=True, exist_ok=True)
        (data_dir / "photos").mkdir(exist_ok=True)
        (data_dir / "products").mkdir(exist_ok=True)
        self._lock = threading.Lock()
        self._conn = sqlite3.connect(data_dir / "parc.db", check_same_thread=False)
        self._conn.row_factory = sqlite3.Row
        self._conn.execute("PRAGMA foreign_keys = ON")
        self._conn.executescript(SCHEMA)
        self._migrate()

    def _migrate(self) -> None:
        """Add columns introduced after a database was created (no data loss)."""
        columns = {r["name"] for r in self._conn.execute("PRAGMA table_info(packing_sessions)")}
        if "item_index" not in columns:
            with self._conn:
                self._conn.execute(
                    "ALTER TABLE packing_sessions ADD COLUMN item_index INTEGER NOT NULL DEFAULT 0")

    # ---- helpers ----
    def _query(self, sql: str, args: tuple = ()) -> list[sqlite3.Row]:
        with self._lock:
            return self._conn.execute(sql, args).fetchall()

    def _write(self, sql: str, args: tuple = ()) -> int:
        with self._lock, self._conn:
            return self._conn.execute(sql, args).lastrowid

    # ---- seed ----
    def is_empty(self) -> bool:
        return not self._query("SELECT 1 FROM orders LIMIT 1")

    def load_seed(self, seed_file: Path) -> None:
        data = json.loads(seed_file.read_text())
        with self._lock, self._conn:
            c = self._conn
            for table in ("alerts", "inspections", "photos", "packing_sessions", "order_lines", "orders"):
                c.execute(f"DELETE FROM {table}")
            for p in data["products"]:
                c.execute(
                    "INSERT INTO products (sku, name, variant) VALUES (?, ?, ?) "
                    "ON CONFLICT(sku) DO UPDATE SET name=excluded.name, variant=excluded.variant",
                    (p["sku"], p["name"], p.get("variant", "")))
            for o in data["orders"]:
                c.execute("INSERT INTO orders (id, status) VALUES (?, ?)", (o["id"], o["status"]))
                for pos, line in enumerate(o["lines"]):
                    c.execute("INSERT INTO order_lines VALUES (?, ?, ?, ?)",
                              (o["id"], pos, line["sku"], line["qty"]))

    # ---- products / orders ----
    def product(self, sku: str) -> Product | None:
        rows = self._query("SELECT * FROM products WHERE sku = ?", (sku,))
        return Product(**dict(rows[0])) if rows else None

    def set_product_image(self, sku: str, relative_path: str) -> None:
        self._write("UPDATE products SET image_path = ? WHERE sku = ?", (relative_path, sku))

    def order(self, order_id: str) -> Order | None:
        rows = self._query("SELECT * FROM orders WHERE id = ?", (order_id,))
        if not rows:
            return None
        lines = self._query(
            "SELECT l.sku, l.qty, p.name, p.variant, p.image_path FROM order_lines l "
            "JOIN products p ON p.sku = l.sku WHERE l.order_id = ? ORDER BY l.position",
            (order_id,))
        return Order(
            id=rows[0]["id"], status=rows[0]["status"],
            lines=tuple(OrderLine(r["sku"], r["qty"],
                                  Product(r["sku"], r["name"], r["variant"], r["image_path"]))
                        for r in lines))

    def products(self) -> list[Product]:
        return [Product(**dict(r)) for r in self._query("SELECT * FROM products ORDER BY sku")]

    def orders(self) -> list[Order]:
        return [self.order(i) for i in self.order_ids()]

    def add_order(self, order_id: str, lines: list[tuple[str, int]], status: str = "open") -> None:
        """Create an order. Raises ValueError for a duplicate ID or unknown SKU."""
        with self._lock, self._conn:
            c = self._conn
            if c.execute("SELECT 1 FROM orders WHERE id = ?", (order_id,)).fetchone():
                raise ValueError(f"order {order_id} already exists")
            for sku, _ in lines:
                if not c.execute("SELECT 1 FROM products WHERE sku = ?", (sku,)).fetchone():
                    raise ValueError(f"unknown sku {sku}")
            c.execute("INSERT INTO orders (id, status) VALUES (?, ?)", (order_id, status))
            for pos, (sku, qty) in enumerate(lines):
                c.execute("INSERT INTO order_lines VALUES (?, ?, ?, ?)", (order_id, pos, sku, qty))

    def order_ids(self) -> list[str]:
        return [r["id"] for r in self._query("SELECT id FROM orders ORDER BY id")]

    def set_order_status(self, order_id: str, status: str) -> None:
        self._write("UPDATE orders SET status = ? WHERE id = ?", (status, order_id))

    def has_any_session(self, order_id: str) -> bool:
        return bool(self._query("SELECT 1 FROM packing_sessions WHERE order_id = ? LIMIT 1", (order_id,)))

    def delete_unused_orders(self, order_ids: list[str]) -> None:
        """Remove orders that have no parcels (demo cleanup)."""
        with self._lock, self._conn:
            for order_id in order_ids:
                if self._conn.execute("SELECT 1 FROM packing_sessions WHERE order_id = ?",
                                      (order_id,)).fetchone():
                    continue
                self._conn.execute("DELETE FROM order_lines WHERE order_id = ?", (order_id,))
                self._conn.execute("DELETE FROM orders WHERE id = ?", (order_id,))

    def has_completed_session(self, order_id: str) -> bool:
        return bool(self._query(
            "SELECT 1 FROM packing_sessions WHERE order_id = ? AND status = 'completed'", (order_id,)))

    # ---- sessions ----
    def start_session(self, station_id: str, order_id: str, stage: str, packer: str) -> int:
        return self._write(
            "INSERT INTO packing_sessions (station_id, order_id, packer, stage, status, started_at) "
            "VALUES (?, ?, ?, ?, 'in_progress', ?)", (station_id, order_id, packer, stage, time.time()))

    def set_session_item(self, session_id: int, item_index: int) -> None:
        self._write("UPDATE packing_sessions SET item_index = ? WHERE id = ?", (item_index, session_id))

    def set_session_packer(self, session_id: int, packer: str) -> None:
        self._write("UPDATE packing_sessions SET packer = ? WHERE id = ?", (packer, session_id))

    def open_sessions(self, station_id: str) -> list[dict]:
        """In-progress sessions of a station, newest first (restored after a restart)."""
        return [dict(r) for r in self._query(
            "SELECT * FROM packing_sessions WHERE station_id = ? AND status = 'in_progress' "
            "ORDER BY started_at DESC", (station_id,))]

    def inspections_of(self, session_id: int) -> list[dict]:
        return [dict(r) for r in self._query(
            "SELECT * FROM inspections WHERE session_id = ? ORDER BY attempt", (session_id,))]

    def station_packer(self, station_id: str) -> str | None:
        rows = self._query("SELECT packer FROM stations WHERE station_id = ?", (station_id,))
        return rows[0]["packer"] if rows else None

    def set_station_packer(self, station_id: str, packer: str) -> None:
        self._write("INSERT INTO stations (station_id, packer) VALUES (?, ?) "
                    "ON CONFLICT(station_id) DO UPDATE SET packer = excluded.packer",
                    (station_id, packer))

    def set_session_stage(self, session_id: int, stage: str) -> None:
        self._write("UPDATE packing_sessions SET stage = ? WHERE id = ?", (stage, session_id))

    def end_session(self, session_id: int, status: str, note: str | None = None) -> None:
        self._write("UPDATE packing_sessions SET status = ?, ended_at = ?, note = ? WHERE id = ?",
                    (status, time.time(), note, session_id))

    # ---- photos / inspections ----
    def add_photo(self, session_id: int | None, station_id: str, stage: str, path: str) -> int:
        return self._write(
            "INSERT INTO photos (session_id, station_id, stage, path, taken_at) VALUES (?, ?, ?, ?, ?)",
            (session_id, station_id, stage, path, time.time()))

    def attach_photo(self, photo_id: int, session_id: int) -> None:
        self._write("UPDATE photos SET session_id = ? WHERE id = ?", (session_id, photo_id))

    def photo_path(self, photo_id: int) -> str | None:
        rows = self._query("SELECT path FROM photos WHERE id = ?", (photo_id,))
        return rows[0]["path"] if rows else None

    def add_inspection(self, session_id: int, attempt: int, verdict: str, confidence: float,
                       result: dict) -> int:
        return self._write(
            "INSERT INTO inspections (session_id, attempt, verdict, confidence, result_json, created_at) "
            "VALUES (?, ?, ?, ?, ?, ?)",
            (session_id, attempt, verdict, confidence, json.dumps(result), time.time()))

    def mark_overridden(self, inspection_id: int) -> None:
        self._write("UPDATE inspections SET overridden = 1 WHERE id = ?", (inspection_id,))

    def add_alert(self, station_id: str, session_id: int | None, order_id: str | None,
                  code: str, message: str) -> None:
        self._write("INSERT INTO alerts (station_id, session_id, order_id, code, message, created_at) "
                    "VALUES (?, ?, ?, ?, ?, ?)",
                    (station_id, session_id, order_id, code, message, time.time()))

    def alerts(self, since: float = 0.0) -> list[dict]:
        return [dict(r) for r in self._query(
            "SELECT * FROM alerts WHERE created_at >= ? ORDER BY created_at DESC", (since,))]

    # ---- demo helpers ----
    def last_ids(self) -> dict[str, int]:
        """Highest row id per table, to find rows created after this point."""
        out = {}
        for table in ("packing_sessions", "photos", "inspections", "alerts"):
            out[table] = self._query(f"SELECT COALESCE(MAX(id), 0) AS m FROM {table}")[0]["m"]
        return out

    def retime_since(self, mark: dict[str, int], start: float, end: float) -> None:
        """Move rows created after `mark` into [start, end] (keeps their order)."""
        with self._lock, self._conn:
            c = self._conn
            c.execute("UPDATE packing_sessions SET started_at = ?, "
                      "ended_at = CASE WHEN ended_at IS NULL THEN NULL ELSE ? END WHERE id > ?",
                      (start, end, mark["packing_sessions"]))
            for table, column in (("photos", "taken_at"), ("inspections", "created_at"),
                                  ("alerts", "created_at")):
                ids = [r["id"] for r in c.execute(
                    f"SELECT id FROM {table} WHERE id > ? ORDER BY id", (mark[table],))]
                for i, row_id in enumerate(ids):
                    when = start + (end - start) * (i + 1) / (len(ids) + 1)
                    c.execute(f"UPDATE {table} SET {column} = ? WHERE id = ?", (when, row_id))

    # ---- report ----
    def report_rows(self, limit: int = 200) -> list[dict]:
        sessions = self._query(
            "SELECT * FROM packing_sessions ORDER BY started_at DESC LIMIT ?", (limit,))
        out = []
        for s in sessions:
            photos = self._query(
                "SELECT id, stage, taken_at FROM photos WHERE session_id = ? ORDER BY taken_at", (s["id"],))
            insp = self._query(
                "SELECT attempt, verdict, confidence, overridden, result_json FROM inspections "
                "WHERE session_id = ? ORDER BY attempt", (s["id"],))
            out.append({**dict(s), "photos": [dict(p) for p in photos],
                        "inspections": [dict(i) for i in insp]})
        return out
