# plate_cv — Model Documentation

## Overview

Two-stage pipeline for Spanish licence plate detection and recognition:

1. **Detection** — YOLOv8n fine-tuned to locate plate bounding boxes in the image
2. **OCR** — EasyOCR reads the text from each cropped plate, with a Spanish-plate regex to clean the result

---

## Stage 1 — Plate Detector (YOLO)

### Architecture

| Property | Value |
|---|---|
| Base model | YOLOv8n (nano) |
| Task | Object detection — single class `plate` |
| Framework | [Ultralytics](https://github.com/ultralytics/ultralytics) |
| Weights | `plate_cv/data/runs/plate_detector/weights/best.pt` |

### Training

| Parameter | Value |
|---|---|
| Epochs | 50 |
| Image size | 2048 px (derived from training images) |
| Batch size | 8 |
| Augmentation | Yes |

### Results (training run `plate_detector`)

| Metric | Final epoch |
|---|---|
| mAP50 | 0.9950 | 
| mAP50-95 | 0.8232 | 
| Precision | 0.9910 |
| Recall | 1.0000 |
| Val box loss | 0.7653 |

### Dataset

- Source: [Roboflow](https://roboflow.com) — Spanish licence plates
- Splits: `train` / `valid` / `test`
- Single class: `plate`
- Config: `plate_cv/data/roboflow/data.yaml`

### Weight resolution

`get_best_weights()` ([models/yolo.py](src/plate_cv/models/yolo.py)) scans `data/runs/` for all directories matching `plate_detector*` that contain `weights/best.pt`, and returns the one from the most recent run. This means retraining automatically replaces the active weights without any config change.

Image size at inference is derived from the actual training images (longest side, rounded up to the nearest multiple of 32) via `get_imgsz()`.

---

## Stage 2 — OCR (EasyOCR)

| Property | Value |
|---|---|
| Library | [EasyOCR](https://github.com/JaidedAI/EasyOCR) |
| Language | English |
| Device | CPU |
| Allowlist | `0-9 A-Z` (characters that appear on Spanish plates) |

### Preprocessing ([ocr.py](src/plate_cv/ocr.py))

Each crop is preprocessed before OCR:

1. Upscale to minimum 300 px wide (LANCZOS) if too small
2. Convert to grayscale
3. Contrast enhancement ×2
4. Sharpness enhancement ×2 + extra `SHARPEN` filter

### Post-processing

EasyOCR returns multiple candidate strings. The one with the highest confidence is selected. A regex `\d{4}[\s\-]?[A-Z]{3}` is applied to extract a clean Spanish plate (`DDDDLLL`). If the regex matches, `plate` is set; otherwise `plate` is `null` and `text` holds the raw OCR output.

---

## Pipeline API ([pipeline.py](src/plate_cv/pipeline.py))

```python
from plate_cv.pipeline import load_pipeline, run_pipeline

# Load models once — call this at startup
pipeline = load_pipeline()

# Run on an image file
results = run_pipeline(source="path/to/image.jpg", pipeline=pipeline)
# results: list of dicts with keys: path, plate, text, confidence
```

### `load_pipeline(weights=None, imgsz=None) → dict`

Loads the YOLO detector and EasyOCR reader into memory. Pass `weights` or `imgsz` to override the defaults. Returns `{"detector": ..., "imgsz": ..., "reader": ...}`.

### `run_pipeline(source, crops_dir=..., conf=0.5, pipeline=None) → list[dict]`

| Arg | Default | Description |
|---|---|---|
| `source` | — | Image file or directory |
| `crops_dir` | `data/manual/test/crops` | Where to save intermediate plate crops |
| `conf` | `0.5` | Minimum YOLO detection confidence |
| `pipeline` | `None` | Preloaded dict from `load_pipeline()` — loads fresh if omitted |

Returns one dict per detected plate:

| Key | Type | Description |
|---|---|---|
| `path` | `Path` | Path to the saved crop file |
| `plate` | `str \| None` | Clean Spanish plate string, or `None` |
| `text` | `str` | Raw OCR output |
| `confidence` | `float` | EasyOCR confidence `[0, 1]` |

---

## File layout

```
plate_cv/
├── src/plate_cv/
│   ├── pipeline.py          # load_pipeline / run_pipeline
│   ├── crop.py              # YOLO inference → save crops
│   ├── ocr.py               # EasyOCR preprocessing + reading
│   ├── models/
│   │   └── yolo.py          # get_best_weights, get_imgsz, train, evaluate
│   └── __special__.py       # DATA_PATH, MANUAL_IMAGES_PATH constants
└── data/
    ├── roboflow/            # Training dataset (YOLO format)
    └── runs/
        └── plate_detector/
            ├── weights/
            │   ├── best.pt  # Active weights
            │   └── last.pt
            ├── results.csv  # Per-epoch metrics
            └── README.md    # Auto-generated run report
```

---

## Retraining

```python
from plate_cv.models.yolo import setup_labels, train, evaluate

setup_labels()   # Create symlinks + write dataset.yaml for this machine
train(epochs=50, model_size="n", augment=True)
evaluate()
```

A new run directory (`plate_detector2`, `plate_detector3`, …) is created automatically. `get_best_weights()` will pick it up on the next startup.
