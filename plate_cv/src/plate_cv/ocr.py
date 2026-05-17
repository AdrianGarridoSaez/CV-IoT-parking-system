import re
from pathlib import Path


# Matches Spanish plate format: 4 digits + 3 letters (e.g. 1234-ABC or 1234ABC)
_PLATE_RE = re.compile(r"\d{4}[\s\-]?[A-Z]{3}", re.IGNORECASE)

# Only characters that can appear on a Spanish plate
_PLATE_ALLOWLIST = "0123456789ABCDEFGHJKLMNPRSTUVWXYZ"

# Minimum width to feed into OCR — upscale if smaller
_MIN_OCR_WIDTH = 300


def _load_reader():
    import easyocr
    return easyocr.Reader(["en"], gpu=False, verbose=False)


def _preprocess(image_path):
    """Return a contrast-enhanced, sharpened, grayscale upscale of the crop."""
    from PIL import Image, ImageEnhance, ImageFilter

    img = Image.open(image_path).convert("RGB")

    # Upscale if too small — OCR accuracy drops on tiny images
    w, h = img.size
    if w < _MIN_OCR_WIDTH:
        scale = _MIN_OCR_WIDTH / w
        img = img.resize((int(w * scale), int(h * scale)), Image.LANCZOS)

    img = img.convert("L")                          # grayscale
    img = ImageEnhance.Contrast(img).enhance(2.0)   # boost contrast
    img = ImageEnhance.Sharpness(img).enhance(2.0)  # sharpen
    img = img.filter(ImageFilter.SHARPEN)

    return img


def read_plate(image_path, reader=None, preprocess=True):
    """Run OCR on a single cropped plate image.

    Args:
        image_path (str | Path): Path to the cropped plate image.
        reader (easyocr.Reader, optional): Reuse an existing reader to avoid reloading the model.
        preprocess (bool, optional): Apply contrast/sharpness enhancement before OCR. Defaults to True.

    Returns:
        dict: {
            'path': Path,
            'raw': list of (bbox, text, confidence) from EasyOCR,
            'text': best candidate string (highest confidence),
            'confidence': float,
            'plate': cleaned plate string if it matches plate format, else None,
        }
    """
    import numpy as np

    if reader is None:
        reader = _load_reader()

    source = np.array(_preprocess(image_path)) if preprocess else str(image_path)
    results = reader.readtext(source, allowlist=_PLATE_ALLOWLIST)

    if not results:
        return {"path": Path(image_path), "raw": [], "text": "", "confidence": 0.0, "plate": None}

    best = max(results, key=lambda r: r[2])
    _, text, conf = best
    text = text.strip().upper()

    match = _PLATE_RE.search(text)
    plate = match.group(0).replace(" ", "").replace("-", "") if match else None

    return {
        "path": Path(image_path),
        "raw": results,
        "text": text,
        "confidence": conf,
        "plate": plate,
    }


def read_plates(image_paths, reader=None, preprocess=True):
    """Run OCR on a list of cropped plate images.

    Reuses a single EasyOCR reader instance across all images.

    Args:
        image_paths (list[str | Path]): Crop files, e.g. output of crop_plates().
        reader (easyocr.Reader, optional): Reuse an existing reader.
        preprocess (bool, optional): Apply contrast/sharpness enhancement before OCR. Defaults to True.

    Returns:
        list[dict]: One result dict per image (see read_plate).
    """
    if reader is None:
        reader = _load_reader()

    return [read_plate(p, reader=reader, preprocess=preprocess) for p in image_paths]
