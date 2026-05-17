from pathlib import Path
from plate_cv.crop import load_model, crop_plates
from plate_cv.ocr import _load_reader, read_plates
from plate_cv.__special__ import DATA_PATH


_DEFAULT_CROPS_DIR = Path(DATA_PATH) / "manual" / "test" / "crops"


def load_pipeline(weights=None, imgsz=None):
    """Load the detector and OCR models once for reuse.

    Args:
        weights (str | Path, optional): YOLO weights. Defaults to latest training run.
        imgsz (int, optional): Inference image size. Defaults to value from get_imgsz().

    Returns:
        dict with keys 'detector', 'imgsz', 'reader'.
    """
    print("Loading detector...")
    detector, imgsz = load_model(weights=weights, imgsz=imgsz)
    print("Loading OCR reader...")
    reader = _load_reader()
    print("Pipeline ready.")
    return {"detector": detector, "imgsz": imgsz, "reader": reader}


def run_pipeline(source, crops_dir=_DEFAULT_CROPS_DIR, conf=0.3, pipeline=None):
    """Detect, crop and read licence plates from an image or directory.

    Args:
        source (str | Path): Image file or directory of images.
        crops_dir (str | Path, optional): Where to save intermediate crops.
        conf (float, optional): Minimum detection confidence. Defaults to 0.3.
        pipeline (dict, optional): Preloaded models from load_pipeline(). Loads fresh if None.

    Returns:
        list[dict]: OCR result dicts (see ocr.read_plate), each with an added 'crop' key.
    """
    if pipeline is None:
        pipeline = load_pipeline()

    crops = crop_plates(
        source=source,
        output_dir=crops_dir,
        conf=conf,
        model=pipeline["detector"],
        imgsz=pipeline["imgsz"],
    )

    if not crops:
        print("No plates detected above confidence threshold.")
        return []

    results = read_plates(crops, reader=pipeline["reader"])

    for r in results:
        print(f"{r['path'].name}  ->  {r['plate'] or r['text']}  (conf: {r['confidence']:.2f})")

    return results


if __name__ == "__main__":
    import argparse

    parser = argparse.ArgumentParser(description="Licence plate detection and OCR pipeline")
    parser.add_argument("source", help="Image file or directory")
    parser.add_argument("--crops-dir", default=str(_DEFAULT_CROPS_DIR), help="Where to save crops")
    parser.add_argument("--conf", type=float, default=0.3, help="Detection confidence threshold")
    args = parser.parse_args()

    pipeline = load_pipeline()
    run_pipeline(source=args.source, crops_dir=args.crops_dir, conf=args.conf, pipeline=pipeline)
