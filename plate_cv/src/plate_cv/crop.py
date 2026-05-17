from pathlib import Path
from PIL import Image
from plate_cv.models.yolo import get_best_weights

# Universal fallback if no training metadata is available. Real value is
# read from args.yaml next to the weights — see _read_trained_imgsz below.
_FALLBACK_INFERENCE_IMGSZ = 640


def _read_trained_imgsz(weights_path: Path, default: int = _FALLBACK_INFERENCE_IMGSZ) -> int:
    """Read the imgsz the model was trained with from YOLO's args.yaml.

    Ultralytics writes runs/<name>/args.yaml alongside weights/best.pt with the
    full training configuration. Using that value at inference avoids the
    detection collapsing when the trained imgsz is very different from the
    YOLO default (640) — e.g. our model trained at 2048.

    Falls back to ``default`` if args.yaml is missing or unparseable.
    """
    args_yaml = Path(weights_path).parent.parent / "args.yaml"  # weights/best.pt → ../args.yaml
    if not args_yaml.exists():
        return default
    try:
        import yaml  # PyYAML ships with ultralytics
        with open(args_yaml) as f:
            data = yaml.safe_load(f) or {}
        value = int(data.get("imgsz", default))
        return value if value >= 32 else default
    except Exception:
        return default


def load_model(weights=None, imgsz=None):
    """Load the YOLO detection model once for reuse across calls.

    Args:
        weights (str | Path, optional): Model weights. Defaults to latest training run.
        imgsz (int, optional): Inference image size. Defaults to the imgsz the model
            was trained at (read from args.yaml), falling back to 640 if unknown.

    Returns:
        tuple: (model, imgsz)
    """
    from ultralytics import YOLO

    if weights is None:
        weights = get_best_weights()
    if imgsz is None:
        imgsz = _read_trained_imgsz(Path(weights))

    return YOLO(str(weights)), imgsz


def crop_plates(source, output_dir, conf=0.5, model=None, imgsz=None):
    """Detect licence plates in images and save each crop above the confidence threshold.

    Args:
        source (str | Path): Image file or directory of images.
        output_dir (str | Path): Directory where cropped plates will be saved.
        conf (float, optional): Minimum confidence to keep a detection. Defaults to 0.5.
        model (ultralytics.YOLO, optional): Preloaded model from load_model(). Loads a new one if None.
        imgsz (int, optional): Inference image size. Defaults to value from get_imgsz().

    Returns:
        list[Path]: Paths to all saved crop files.
    """
    if model is None:
        model, imgsz = load_model(imgsz=imgsz)
    elif imgsz is None:
        imgsz = get_imgsz()

    output_dir = Path(output_dir)
    output_dir.mkdir(parents=True, exist_ok=True)

    results = model.predict(source=str(source), imgsz=imgsz, conf=conf, save=False, verbose=False)

    saved = []
    for result in results:
        image_path = Path(result.path)
        img = Image.open(image_path)

        for i, box in enumerate(result.boxes):
            if float(box.conf) < conf:
                continue
            x1, y1, x2, y2 = (int(v) for v in box.xyxy[0])
            crop = img.crop((x1, y1, x2, y2))
            out_path = output_dir / f"{image_path.stem}_plate{i}_conf{float(box.conf):.2f}.jpg"
            crop.save(out_path)
            saved.append(out_path)
            print(f"Saved crop: {out_path}")

    return saved
