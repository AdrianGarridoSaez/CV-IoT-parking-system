from pathlib import Path
from ultralytics import YOLO
from plate_cv.__special__ import MANUAL_IMAGES_PATH, DATA_PATH


DATASET_YAML = Path(DATA_PATH) / "manual" / "dataset.yaml"
RUNS_PATH = Path(DATA_PATH) / "runs"


def get_best_weights() -> Path:
    """Return the best.pt from the most recent plate_detector training run."""
    import re
    runs = [
        p for p in RUNS_PATH.iterdir()
        if re.fullmatch(r"plate_detector\d*", p.name) and (p / "weights" / "best.pt").exists()
    ]
    if not runs:
        raise FileNotFoundError(f"No completed training runs found in {RUNS_PATH}")
    latest = max(runs, key=lambda p: p.stat().st_mtime)
    return latest / "weights" / "best.pt"


BEST_WEIGHTS = RUNS_PATH / "plate_detector" / "weights" / "best.pt"


def get_imgsz() -> int:
    """Return the YOLO imgsz derived from the actual training images.

    Reads the first image in the train split, takes the longest side, and
    rounds up to the nearest multiple of 32 (required by YOLO).
    """
    from PIL import Image

    images_dir = Path(MANUAL_IMAGES_PATH) / "train" / "images"
    first = next(images_dir.iterdir())
    w, h = Image.open(first).size
    longest = max(w, h)
    return (longest + 31) // 32 * 32


def setup_labels():
    """Create symlinks so YOLO can find labels at the expected paths, and write
    dataset.yaml with the correct absolute path for this machine.

    YOLO resolves label paths by replacing 'images' with 'labels' in the image
    path. The actual labels live under annotations/labels/{Split}/, so this
    function creates a 'labels' symlink in each split directory pointing to the
    correct location.
    """
    manual = Path(MANUAL_IMAGES_PATH)
    mapping = {
        "train": manual / "train" / "annotations" / "labels" / "Train",
        "test":  manual / "test"  / "annotations" / "labels" / "Test",
    }

    for split, src in mapping.items():
        link = manual / split / "labels"
        target = src.resolve()
        if link.is_symlink():
            if link.resolve() == target:
                print(f"Already exists: {link}")
                continue
            link.unlink()
        link.symlink_to(target)
        print(f"Created symlink: {link} -> {target}")

    # Rewrite dataset.yaml with the correct absolute path for this machine
    yaml_content = f"""path: {manual.resolve()}

train: train/images
val: test/images
test: test/images

nc: 1
names:
  - plate
"""
    yaml_path = DATASET_YAML
    yaml_path.write_text(yaml_content)
    print(f"Updated dataset.yaml: {yaml_path}")


def _write_run_report(run_dir: Path, params: dict) -> None:
    """Write a markdown summary of a training run to run_dir/README.md."""
    import csv
    from datetime import datetime

    results_csv = run_dir / "results.csv"
    metrics_md = ""
    if results_csv.exists():
        with open(results_csv) as f:
            rows = list(csv.DictReader(f))
        if rows:
            last = rows[-1]
            best = max(rows, key=lambda r: float(r["metrics/mAP50(B)"]))
            metrics_md = f"""
## Final epoch metrics (epoch {last['epoch'].strip()})

| Metric | Value |
|---|---|
| mAP50 | {float(last['metrics/mAP50(B)']):.4f} |
| mAP50-95 | {float(last['metrics/mAP50-95(B)']):.4f} |
| Precision | {float(last['metrics/precision(B)']):.4f} |
| Recall | {float(last['metrics/recall(B)']):.4f} |
| Val box loss | {float(last['val/box_loss']):.4f} |

## Best epoch (by mAP50)

| Metric | Value |
|---|---|
| Epoch | {best['epoch'].strip()} |
| mAP50 | {float(best['metrics/mAP50(B)']):.4f} |
| mAP50-95 | {float(best['metrics/mAP50-95(B)']):.4f} |
| Precision | {float(best['metrics/precision(B)']):.4f} |
| Recall | {float(best['metrics/recall(B)']):.4f} |
"""

    report = f"""# Run: {run_dir.name}

**Date:** {datetime.now().strftime('%Y-%m-%d %H:%M')}

## Parameters

| Parameter | Value |
|---|---|
| model | yolov8{params['model_size']} |
| epochs | {params['epochs']} |
| imgsz | {params['imgsz']} |
| batch | {params['batch']} |
| augment | {params['augment']} |
{metrics_md}
## Files

- `weights/best.pt` — best checkpoint
- `weights/last.pt` — last checkpoint
- `results.csv` — per-epoch metrics
"""
    (run_dir / "README.md").write_text(report)
    print(f"Run report written: {run_dir / 'README.md'}")


def train(epochs=50, imgsz=None, batch=8, model_size="n", augment=False):
    """Train a YOLOv8 model on the manual plate dataset.

    Args:
        epochs (int, optional): Number of training epochs. Defaults to 50.
        imgsz (int, optional): Input image size. Defaults to 640.
        batch (int, optional): Batch size. Defaults to 8.
        model_size (str, optional): YOLOv8 model variant ('n', 's', 'm', 'l', 'x'). Defaults to 'n'.
        augment (bool, optional): Apply data augmentation during training. Defaults to False.
    """
    if imgsz is None:
        imgsz = get_imgsz()

    model = YOLO(f"yolov8{model_size}.pt")

    model.train(
        data=str(DATASET_YAML),
        epochs=epochs,
        imgsz=imgsz,
        batch=batch,
        augment=augment,
        project=str(RUNS_PATH),
        name="plate_detector",
    )

    run_dir = get_best_weights().parent.parent
    _write_run_report(run_dir, dict(epochs=epochs, imgsz=imgsz, batch=batch, model_size=model_size, augment=augment))


def evaluate(weights=None, imgsz=None):
    """Evaluate the trained model on the test split and print metrics.

    Args:
        weights (str | Path, optional): Path to model weights. Defaults to best.pt from last training run.
        imgsz (int, optional): Input image size. Defaults to 640.

    Returns:
        ultralytics.utils.metrics.DetMetrics: Evaluation metrics (mAP, precision, recall, etc.).
    """
    if weights is None:
        weights = get_best_weights()
    if imgsz is None:
        imgsz = get_imgsz()

    model = YOLO(str(weights))

    metrics = model.val(
        data=str(DATASET_YAML),
        split="test",
        imgsz=imgsz,
        project=str(RUNS_PATH),
        name="plate_detector_eval",
    )

    print(f"mAP50:     {metrics.box.map50:.4f}")
    print(f"mAP50-95:  {metrics.box.map:.4f}")
    print(f"Precision: {metrics.box.mp:.4f}")
    print(f"Recall:    {metrics.box.mr:.4f}")

    return metrics


def predict(source, weights=None, imgsz=None, conf=0.25):
    """Run inference on an image or directory and save results.

    Args:
        source (str | Path): Image path, directory, or URL.
        weights (str | Path, optional): Path to model weights. Defaults to best.pt from last training run.
        imgsz (int, optional): Input image size. Defaults to 640.
        conf (float, optional): Confidence threshold. Defaults to 0.25.

    Returns:
        list: List of ultralytics Results objects.
    """
    if weights is None:
        weights = get_best_weights()
    if imgsz is None:
        imgsz = get_imgsz()

    model = YOLO(str(weights))

    results = model.predict(
        source=str(source),
        imgsz=imgsz,
        conf=conf,
        project=str(RUNS_PATH),
        name="plate_detector_predict",
        save=True,
    )

    return results


if __name__ == "__main__":
    setup_labels()
    train()
    evaluate()
