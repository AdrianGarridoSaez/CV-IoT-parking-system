from pathlib import Path
import numpy as np


def check_dataset(images_dir, labels_dir, ext=(".jpg", ".png", ".jpeg")):
    """Checks consistency between image and label files in a dataset split.

    Compares the base filenames of images and labels to detect mismatches:
    images missing a label file and label files missing a corresponding image.

    Args:
        images_dir (str | Path): Directory containing the image files.
        labels_dir (str | Path): Directory containing the label .txt files.
        ext (tuple, optional): Image extensions to consider. Defaults to (".jpg", ".png", ".jpeg").

    Returns:
        tuple: (images_without_labels, labels_without_images) — both are sorted lists of base filenames.
    """
    images_dir = Path(images_dir)
    labels_dir = Path(labels_dir)

    # Obtener nombres base (sin extensión)
    image_files = np.array([p.stem for p in images_dir.glob("*") if p.suffix.lower() in ext])
    label_files = np.array([p.stem for p in labels_dir.glob("*.txt")])

    # Convertir a sets para operaciones rápidas
    image_set = set(image_files)
    label_set = set(label_files)

    # Diferencias
    images_without_labels = sorted(image_set - label_set)
    labels_without_images = sorted(label_set - image_set)

    # Resultados
    print("=== RESUMEN DATASET ===")
    print(f"Total imágenes: {len(image_set)}")
    print(f"Total labels:   {len(label_set)}")
    print()

    print(f"Imágenes SIN label: {len(images_without_labels)}")
    print(f"Labels SIN imagen: {len(labels_without_images)}")
    print()

    # Mostrar algunos ejemplos
    if images_without_labels:
        print("Ejemplos de imágenes sin label:")
        print(images_without_labels[:10])

    if labels_without_images:
        print("\nEjemplos de labels sin imagen:")
        print(labels_without_images[:10])

    return images_without_labels, labels_without_images

if __name__ == "__main__":
    from pathlib import Path
    from plate_cv.__special__ import MANUAL_IMAGES_PATH

    for split in ("train", "test"):
        print(f"\n=== {split.upper()} ===")
        images_dir = Path(MANUAL_IMAGES_PATH) / split / "images"
        print(f"Revisando imágenes en: {images_dir}")
        labels_dir = Path(MANUAL_IMAGES_PATH) / split / "annotations" / "labels" / split.capitalize()
        print(f"Revisando labels en: {labels_dir}")
        check_dataset(images_dir, labels_dir)
        