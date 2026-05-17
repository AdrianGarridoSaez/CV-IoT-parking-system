#!/usr/bin/env python3
"""
Send a single image to the web service for plate detection.

Mirrors what the dashboard does when the user picks a spot, drops an image,
and clicks "Scan plate & park": the web service forwards the image to the
pipeline (YOLO + EasyOCR), and on success stores an active visit linked to
the chosen space_id (which also occupies that spot atomically).

Usage:
    python tools/send_image.py <image_path> --space <SPACE_ID> [--url URL]

Example:
    python tools/send_image.py plate_cv/data/manual/raw/car01.jpg --space A1
    python tools/send_image.py car.jpg --space A2 --url http://192.168.1.50:8080/api/scan
"""

import argparse
import sys
from pathlib import Path

try:
    import requests
except ImportError:
    print("requests library not found. Install with: pip install requests")
    sys.exit(1)


def main():
    parser = argparse.ArgumentParser(description="Upload an image to the web service")
    parser.add_argument("image", help="Path to the image file")
    parser.add_argument("--space", required=True,
                        help="Parking space to assign this car to (e.g. A1). Must be FREE.")
    parser.add_argument("--url", default="http://localhost:8080/api/scan",
                        help="Web service scan endpoint (default: http://localhost:8080/api/scan)")
    args = parser.parse_args()

    img_path = Path(args.image)
    if not img_path.exists():
        print(f"ERROR: File not found: {img_path}")
        sys.exit(1)

    print(f"Uploading {img_path.name} → {args.url}  (spot: {args.space})")

    with open(img_path, "rb") as fh:
        resp = requests.post(
            args.url,
            files={"image": (img_path.name, fh, "image/jpeg")},
            data={"space_id": args.space},
            timeout=60,
        )

    if resp.ok:
        result = resp.json()
        stored = result.get("stored", [])
        if stored:
            for s in stored:
                conf = s.get("confidence")
                print(f"  plate={s.get('plate','?')}  conf={conf}  "
                      f"entry_ts={s.get('entry_ts','?')}  id={s.get('id')}")
        else:
            print("  (no plate detected — nothing stored)")
        print(f"\nFull response: {result}")
    else:
        try:
            body = resp.json()
        except Exception:
            body = resp.text
        print(f"ERROR {resp.status_code}: {body}")
        sys.exit(1)


if __name__ == "__main__":
    main()
