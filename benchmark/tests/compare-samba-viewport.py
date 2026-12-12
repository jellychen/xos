"""Compare one Samba frame or complete pose and IBL suites with Three.js r187."""

import argparse
from io import BytesIO
from pathlib import Path

from PIL import Image, ImageChops, ImageCms, ImageStat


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


def compare(reference_path: Path, actual_path: Path, exact: bool = False) -> bool:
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

    if exact:
        # Check each channel explicitly. An unchanged alpha plane must never hide RGB errors.
        extrema = ImageChops.difference(reference, actual).getextrema()
        peak = max(high for _, high in extrema)
        print(f"{actual_path}  RGBA peak {peak}/255")
        return peak == 0

    # Measure alpha separately so transparent padding cannot dilute a darkening of the model.
    alpha_error = ImageChops.difference(ref_alpha, actual_alpha)
    alpha_mean = ImageStat.Stat(alpha_error).sum[0] / union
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
    # Use the reference luminance to select the same shadows in each capture. Bright clothing
    # can otherwise dominate a whole-character score when the low end loses its sRGB transfer.
    shadows = ImageChops.darker(opaque, reference.convert("L").point(
        lambda value: 255 if 16 <= value < 128 else 0
    ))
    dark_mean = sum(ImageStat.Stat(diff, shadows).mean) / 3 if shadows.getbbox() else 0
    print(f"{actual_path}  silhouette IoU {overlap:.6f}  RGB MAE {mean:.4f}/255  "
          f"P95 {p95}/255  dark MAE {dark_mean:.4f}/255  alpha MAE {alpha_mean:.4f}/255")
    return (overlap >= 0.995 and mean <= 2 and p95 <= 4
            and dark_mean <= 2 and alpha_mean <= 1)


def compare_suite(reference: Path, capture: Path, runs: int, exact: bool) -> bool:
    """Require every pose and its environment control, including every requested window lifetime."""
    names = ("pose-0.png", "pose-1.png", "ibl-off.png")
    prefixes = [f"run-{index}-" for index in range(runs)] if runs else [""]
    passed = True
    for prefix in prefixes:
        for name in names:
            passed &= compare(reference / name, capture / (prefix + name), exact)
    return passed


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("reference", type=Path)
    parser.add_argument("capture", type=Path, nargs="+")
    parser.add_argument("--exact", action="store_true",
                        help="Require identical RGBA across modes using the same backend")
    parser.add_argument("--window-runs", type=int, default=0,
                        help="Check this many numbered window lifetimes in each capture directory")
    args = parser.parse_args()
    if args.window_runs < 0 or (args.window_runs and not args.reference.is_dir()):
        parser.error("--window-runs requires a reference directory and a nonnegative count")
    success = True
    for folder in args.capture:
        try:
            if args.reference.is_dir():
                success &= compare_suite(args.reference, folder, args.window_runs, args.exact)
            else:
                success &= compare(args.reference, folder, args.exact)
        except (OSError, ValueError) as error:
            print(f"{folder}  {error}")
            success = False
    raise SystemExit(0 if success else 1)
