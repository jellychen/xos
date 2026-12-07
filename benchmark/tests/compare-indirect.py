"""Compare Metal, GLES and Vulkan captures of the same HDR screen-lighting scene."""

import argparse
from pathlib import Path


def read_ppm(path: Path) -> bytes:
    """Read the fixed 960x640 P6 fixture from render_tests."""
    signature, size, maximum, pixels = path.read_bytes().split(b"\n", 3)
    if (signature, size, maximum) != (b"P6", b"960 640", b"255") or len(pixels) != 960 * 640 * 3:
        raise ValueError(f"Unexpected capture format in {path}")
    return pixels


def compare(directory: Path) -> None:
    """Reject lighting differences beyond the raster and probe rounding tolerance."""
    modes = {"off": 1, "gi": 1, "gi-ao": 1, "gi-screen": 4, "ssr": 1, "all": 1}
    metal = {mode: read_ppm(directory / f"metal-{mode}.ppm") for mode in modes}
    illuminated = sum(yes > no + 8 for yes, no in zip(metal["gi"], metal["off"]))
    if illuminated < 20_000:
        raise ValueError(f"The fixture did not exercise enough diffuse bounce coverage: {illuminated}")
    reflected = sum(abs(yes - no) > 8 for yes, no in zip(metal["ssr"], metal["off"]))
    if reflected < 100:
        raise ValueError(f"The fixture did not exercise enough reflection coverage: {reflected}")
    for backend in ("gles", "vulkan"):
        for mode, limit in modes.items():
            actual = read_ppm(directory / f"{backend}-{mode}.ppm")
            errors = [abs(a - b) for a, b in zip(actual, metal[mode])]
            maximum = max(errors)
            mean = sum(errors) / len(errors)
            outliers = sum(error > limit for error in errors)
            # The ANGLE fixture contains two reflected silhouette pixels where ray hit
            # classification differs. Keep the exception bounded by count and magnitude.
            angle_silhouette = backend == "gles" and mode in ("ssr", "all")
            allowed_outliers = 6 if angle_silhouette else 0
            max_allowed = 64 if angle_silhouette else limit
            if outliers > allowed_outliers or maximum > max_allowed or mean > 0.01:
                raise ValueError(
                    f"{backend} {mode} exceeds the tested RGB tolerances "
                    f"(mean {mean:.6f}/255, maximum {maximum}/255, "
                    f"{outliers} channels above {limit}/255)"
                )
            print(f"{backend} {mode}: mean {mean:.6f}/255, maximum {maximum}/255, "
                  f"{outliers} channels above {limit}/255")


def main() -> None:
    """Load the capture directory produced by the isolated benchmark."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("captures", type=Path)
    compare(parser.parse_args().captures)


if __name__ == "__main__":
    main()
