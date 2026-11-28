"""Stage 1/4 label reading and Stage 3 inspection.

Label: decode QR/barcode locally (zxing-cpp); if nothing decodes and vision_mode=openai,
ask the vision model to read the printed order ID.
Inspection: vision model compares box photos with the order lines (+ reference images).
Mock mode needs no API key: labels still decode for real, inspection answers per settings.
"""
from __future__ import annotations

import base64
import io
import json
import logging
import re
from dataclasses import dataclass, field
from pathlib import Path
from typing import Protocol

import zxingcpp
from PIL import Image

from .config import Settings
from .db import Order

log = logging.getLogger("parc.vision")

ORDER_ID_RE = re.compile(r"^ORD-\d{3,10}$")


@dataclass
class LineCheck:
    sku: str
    expected: int
    seen: int


@dataclass
class InspectionResult:
    verdict: str                      # "pass" | "fail"
    confidence: float                 # 0..1
    lines: list[LineCheck]
    unexpected: list[str] = field(default_factory=list)   # free-text descriptions
    notes: str = ""

    def to_dict(self) -> dict:
        return {"verdict": self.verdict, "confidence": self.confidence,
                "lines": [vars(line) for line in self.lines],
                "unexpected": self.unexpected, "notes": self.notes}


def decode_label(image_bytes: bytes) -> str | None:
    """Return the first decoded order ID from a QR/barcode, or None."""
    try:
        image = Image.open(io.BytesIO(image_bytes))
        image.load()
    except Exception:  # noqa: BLE001 - any undecodable upload is just "unreadable"
        return None
    for result in zxingcpp.read_barcodes(image):
        text = result.text.strip()
        if ORDER_ID_RE.match(text):
            return text
    return None


def apply_rules(raw: dict, order: Order, min_confidence: float) -> InspectionResult:
    """Turn the model's raw answer into a verdict we trust: counts must match exactly,
    nothing unexpected, confidence above threshold. The model's own verdict is ignored."""
    seen = {item["sku"]: int(item["seen"]) for item in raw.get("lines", [])}
    lines = [LineCheck(line.sku, line.qty, seen.get(line.sku, 0)) for line in order.lines]
    unexpected = [str(u) for u in raw.get("unexpected", []) if str(u).strip()]
    confidence = max(0.0, min(1.0, float(raw.get("confidence", 0.0))))
    ok = (all(c.seen == c.expected for c in lines) and not unexpected
          and confidence >= min_confidence)
    return InspectionResult("pass" if ok else "fail", confidence, lines, unexpected,
                            str(raw.get("notes", ""))[:300])


class VisionClient(Protocol):
    def read_label(self, image_bytes: bytes) -> str | None: ...
    def inspect(self, photos: list[bytes], order: Order) -> InspectionResult: ...


class MockVision:
    def __init__(self, settings: Settings) -> None:
        self._settings = settings

    def read_label(self, image_bytes: bytes) -> str | None:
        return decode_label(image_bytes)

    def inspect(self, photos: list[bytes], order: Order) -> InspectionResult:
        if self._settings.mock_inspection == "pass":
            raw = {"lines": [{"sku": l.sku, "seen": l.qty} for l in order.lines],
                   "unexpected": [], "confidence": 0.95, "notes": "mock inspection"}
        else:
            first = order.lines[0]
            raw = {"lines": [{"sku": l.sku, "seen": l.qty - (1 if l is first else 0)}
                             for l in order.lines],
                   "unexpected": ["mock: unknown item"], "confidence": 0.9,
                   "notes": "mock inspection (forced fail)"}
        return apply_rules(raw, order, self._settings.min_inspection_confidence)


INSPECTION_SCHEMA = {
    "type": "object",
    "additionalProperties": False,
    "required": ["lines", "unexpected", "confidence", "notes"],
    "properties": {
        "lines": {"type": "array", "items": {
            "type": "object", "additionalProperties": False, "required": ["sku", "seen"],
            "properties": {"sku": {"type": "string"}, "seen": {"type": "integer"}}}},
        "unexpected": {"type": "array", "items": {"type": "string"}},
        "confidence": {"type": "number"},
        "notes": {"type": "string"},
    },
}

LABEL_SCHEMA = {
    "type": "object", "additionalProperties": False, "required": ["order_id"],
    "properties": {"order_id": {"type": ["string", "null"]}},
}


def _data_url(image_bytes: bytes) -> str:
    return "data:image/jpeg;base64," + base64.b64encode(image_bytes).decode()


def _image(image_bytes: bytes) -> dict:
    # "high" detail: counting small items and reading labels needs full resolution.
    return {"type": "image_url", "image_url": {"url": _data_url(image_bytes), "detail": "high"}}


class OpenAIVision:
    """GPT-luna (or any OpenAI vision model) through Chat Completions with a strict JSON
    schema. `http_client` is only for tests (fake transport, no network)."""

    def __init__(self, settings: Settings, http_client=None) -> None:
        if not settings.openai_api_key:
            raise RuntimeError("VISION_MODE=openai requires OPENAI_API_KEY in backend/.env")
        from openai import OpenAI  # imported lazily so mock mode needs no key

        self._client = OpenAI(api_key=settings.openai_api_key, timeout=60, max_retries=1,
                              http_client=http_client)
        self._settings = settings

    def _ask(self, content: list[dict], name: str, schema: dict) -> dict:
        response = self._client.chat.completions.create(
            model=self._settings.vision_model,
            messages=[{"role": "user", "content": content}],
            response_format={"type": "json_schema",
                             "json_schema": {"name": name, "schema": schema, "strict": True}},
        )
        return json.loads(response.choices[0].message.content or "{}")

    def read_label(self, image_bytes: bytes) -> str | None:
        decoded = decode_label(image_bytes)
        if decoded:
            return decoded
        try:
            raw = self._ask([
                {"type": "text", "text": "This is a shipping label. Return the order ID printed on it "
                 "(format ORD-<digits>), or null if you cannot read one."},
                _image(image_bytes),
            ], "label", LABEL_SCHEMA)
        except Exception:  # noqa: BLE001
            log.exception("vision label fallback failed")
            return None
        text = (raw.get("order_id") or "").strip().upper()
        return text if ORDER_ID_RE.match(text) else None

    def inspect(self, photos: list[bytes], order: Order) -> InspectionResult:
        lines_text = "\n".join(f"- sku {l.sku}: {l.product.name} ({l.product.variant}) x{l.qty}"
                               for l in order.lines)
        content: list[dict] = [{"type": "text", "text": (
            "You inspect an open parcel before it is sealed. Expected contents:\n"
            f"{lines_text}\n"
            "Count how many units of each sku are visible across all photos (do not double count "
            "the same item seen in two photos). List anything that is not one of the expected "
            "products in 'unexpected'. Give your overall confidence 0..1. Reference photos of the "
            "products follow first, then the parcel photos.")}]
        for line in order.lines:
            if line.product.image_path:
                path = self._settings.data_dir / line.product.image_path
                if path.is_file():
                    content.append({"type": "text", "text": f"Reference for sku {line.sku}:"})
                    content.append(_image(path.read_bytes()))
        content.append({"type": "text", "text": "Parcel photos:"})
        content += [_image(p) for p in photos]
        raw = self._ask(content, "inspection", INSPECTION_SCHEMA)
        return apply_rules(raw, order, self._settings.min_inspection_confidence)


def make_vision(settings: Settings) -> VisionClient:
    return OpenAIVision(settings) if settings.vision_mode == "openai" else MockVision(settings)


def product_image_jpeg(path: Path, size: int) -> bytes:
    """Square, letterboxed JPEG for the device screen."""
    image = Image.open(path).convert("RGB")
    image.thumbnail((size, size))
    canvas = Image.new("RGB", (size, size), "white")
    canvas.paste(image, ((size - image.width) // 2, (size - image.height) // 2))
    out = io.BytesIO()
    canvas.save(out, "JPEG", quality=85)
    return out.getvalue()
