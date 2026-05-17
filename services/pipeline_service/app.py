#!/usr/bin/env python3
"""
pipeline_service — pure CV worker.
Loads YOLO + EasyOCR once at startup, then exposes:

    POST /scan      multipart field 'image'  → {"plates": [...], "count": N}
    GET  /health    liveness probe
"""

import tempfile
from pathlib import Path
from flask import Flask, request, jsonify

from plate_cv.pipeline import load_pipeline, run_pipeline

print("Loading pipeline (YOLO + EasyOCR)…")
_pipeline = load_pipeline()
print("Pipeline ready. Waiting for requests.")

app = Flask(__name__)


@app.route("/health")
def health():
    return jsonify({"service": "pipeline", "status": "online"})


@app.route("/scan", methods=["POST"])
def scan():
    if "image" not in request.files:
        return jsonify({"error": "No image field in request"}), 400

    f      = request.files["image"]
    suffix = Path(f.filename or "frame.jpg").suffix or ".jpg"

    with tempfile.NamedTemporaryFile(suffix=suffix, delete=False) as tmp:
        f.save(tmp.name)
        tmp_path = Path(tmp.name)

    try:
        crops_dir = tmp_path.parent / "crops"
        results   = run_pipeline(source=tmp_path, crops_dir=crops_dir, pipeline=_pipeline)
    finally:
        tmp_path.unlink(missing_ok=True)

    plates = [
        {
            "plate":      r["plate"],
            "text":       r["text"],
            "confidence": round(r["confidence"], 3),
        }
        for r in results
    ]

    return jsonify({"plates": plates, "count": len(plates)})


if __name__ == "__main__":
    app.run(host="0.0.0.0", port=5000, debug=False, threaded=True)
