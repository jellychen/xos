"""Check a native Samba frame against its same-pose Three.js WebGL reference."""

import argparse
from io import BytesIO
from pathlib import Path

from PIL import Image, ImageChops, ImageCms


def read_srgb(path: Path) -> Image.Image:
    """Convert a monitor-tagged window capture to the reference space, preserving alpha."""
    with Image.open(path) as source:
        image = source.convert("RGBA")
        profile = source.info.get("icc_profile")
    if profile:
        return ImageCms.profileToProfile(
            image, ImageCms.ImageCmsProfile(BytesIO(profile)),
            ImageCms.createProfile("sRGB"), outputMode="RGBA"
        )
    return image


def compare(reference_path: Path, actual_path: Path) -> bool:
    """Check silhouette overlap first so that a cropped or invisible character cannot pass."""
    reference, actual = read_srgb(reference_path), read_srgb(actual_path)
    if actual.size != reference.size:
        raise ValueError(f"Capture size {actual.size} differs from reference {reference.size}")
    ref_alpha, actual_alpha = reference.getchannel("A"), actual.getchannel("A")
    ref_shape = ref_alpha.point(lambda a: 255 if a > 127 else 0)
    actual_shape = actual_alpha.point(lambda a: 255 if a > 127 else 0)
    common = ImageChops.darker(ref_shape, actual_shape).histogram()[255]
    union = ImageChops.lighter(ref_shape, actual_shape).histogram()[255]
    opaque = ImageChops.darker(ref_alpha, actual_alpha).point(lambda a: 255 if a == 255 else 0)
    samples = opaque.histogram()[255] * 3
    if not samples or not union:
        raise ValueError("Missing visible or fully opaque character pixels")

    # Alpha is tested geometrically. Measure RGB only where both surfaces are fully opaque.
    diff = ImageChops.difference(reference.convert("RGB"), actual.convert("RGB"))
    channels = diff.histogram(mask=opaque)
    counts = [sum(channels[level::256]) for level in range(256)]
    mean = sum(level * count for level, count in enumerate(counts)) / samples
    cumulative = 0
    for p95, count in enumerate(counts):
        cumulative += count
        if cumulative * 100 >= samples * 95:
            break
    overlap = common / union
    print(f"{actual_path.name}  silhouette IoU {overlap:.6f}  RGB MAE {mean:.4f}/255  P95 {p95}/255")
    return overlap >= 0.995 and mean <= 2 and p95 <= 4


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("reference", type=Path)
    parser.add_argument("capture", type=Path)
    args = parser.parse_args()
    raise SystemExit(0 if compare(args.reference, args.capture) else 1)
