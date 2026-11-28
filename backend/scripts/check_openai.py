"""Check the real OpenAI setup in backend/.env (costs one or two small API calls).

    cd backend && .venv/bin/python -m scripts.check_openai [photo.jpg --order ORD-1001]

1. The key works and VISION_MODEL exists for your account.
2. The model reads a printed order ID from a label with no QR code (the label fallback).
3. Optional: inspects your own parcel photo against a demo order.
"""
from __future__ import annotations

import argparse
import io
import sys

from PIL import Image, ImageDraw, ImageFont

from app.config import Settings
from app.db import Database
from app.vision import OpenAIVision


def text_label(order_id: str) -> bytes:
    image = Image.new("RGB", (900, 500), "white")
    draw = ImageDraw.Draw(image)
    try:
        font = ImageFont.truetype("DejaVuSans-Bold.ttf", 72)
    except OSError:
        font = ImageFont.load_default(size=72)
    draw.text((60, 80), "SHIP TO: Demo Customer", fill="black", font=font)
    draw.text((60, 260), order_id, fill="black", font=font)
    out = io.BytesIO()
    image.save(out, "JPEG", quality=90)
    return out.getvalue()


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("photos", nargs="*", help="parcel photo(s) to inspect")
    parser.add_argument("--order", default="ORD-1001")
    args = parser.parse_args()

    settings = Settings()
    if not settings.openai_api_key:
        print("FAIL: OPENAI_API_KEY is empty in backend/.env")
        return 1
    vision = OpenAIVision(settings)
    client = vision._client  # noqa: SLF001 - diagnostics only

    try:
        client.models.retrieve(settings.vision_model)
        print(f"OK   key works; model '{settings.vision_model}' is available")
    except Exception as exc:  # noqa: BLE001
        print(f"FAIL model '{settings.vision_model}': {exc}")
        print("     Check VISION_MODEL in backend/.env against your OpenAI dashboard.")
        return 1

    got = vision.read_label(text_label("ORD-1002"))
    print(("OK  " if got == "ORD-1002" else "FAIL") + f" label read from printed text: {got!r}")

    if args.photos:
        db = Database(settings.data_dir)
        if db.is_empty():
            db.load_seed(settings.seed_file)
        order = db.order(args.order)
        if order is None:
            print(f"FAIL unknown order {args.order}")
            return 1
        photos = [open(p, "rb").read() for p in args.photos]
        result = vision.inspect(photos, order)
        print(f"     inspection of {args.order}: {result.verdict} "
              f"(confidence {result.confidence:.2f})")
        for line in result.lines:
            print(f"       {line.sku}: seen {line.seen} / expected {line.expected}")
        if result.unexpected:
            print(f"       unexpected: {', '.join(result.unexpected)}")
        if result.notes:
            print(f"       notes: {result.notes}")
    return 0 if got == "ORD-1002" else 1


if __name__ == "__main__":
    sys.exit(main())
