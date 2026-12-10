"""Compare the public Simplify3D 4.0.0 cube export with the --calibration-cube fixture."""

import argparse
import hashlib
import json
import math
from pathlib import Path

from gcode_motion import motion


REFERENCE_SHA256 = "6721fa4c60535e0b29218c6ce7243750206b0c03ef442c9b9632f18b49197497"
REFERENCE_URL = "https://gist.github.com/shohei/44251bb84d1cea527c6d0b6e40974d23"


def inspect(path: Path) -> dict:
    """Measure all motion and the per-layer body envelope, excluding skirt from body geometry."""
    bounds = {}
    skirt_filament = 0.0

    def deposit(start, end, filament, comment):
        nonlocal skirt_filament
        if comment == "skirt":
            skirt_filament += filament
            return
        if start[2] != end[2]:
            raise ValueError("Expected a planar cube toolpath")
        extent = bounds.setdefault(end[2], [math.inf, math.inf, -math.inf, -math.inf])
        for x, y, _ in (start, end):
            extent[:] = min(extent[0], x), min(extent[1], y), max(extent[2], x), max(extent[3], y)

    metrics = motion(path, motion_profile=(1000, 2000, 1000, 0.02), on_deposit=deposit)
    if not bounds:
        raise ValueError("No depositing layers found")
    # In this fixture the outermost XY bead is the 0.5 mm external perimeter on every layer.
    widths = [high_x - low_x + 0.5 for low_x, _, high_x, _ in bounds.values()]
    depths = [high_y - low_y + 0.5 for _, low_y, _, high_y in bounds.values()]
    return {
        "sha256": hashlib.sha256(path.read_bytes()).hexdigest(),
        "layers": len(bounds), "first_z_mm": min(bounds), "last_z_mm": max(bounds),
        "x_envelope_range_mm": [min(widths), max(widths)],
        "y_envelope_range_mm": [min(depths), max(depths)],
        "body_filament_mm": metrics["filament_mm"] - skirt_filament,
        "skirt_filament_mm": skirt_filament, "job_motion": metrics,
    }


def main() -> None:
    """Compare explicit files without running or sending any printer commands."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--candidate", type=Path, required=True, help="Export from --calibration-cube")
    parser.add_argument("--reference", type=Path, required=True, help="Original 20mm_cube.gcode from shohei's gist")
    args = parser.parse_args()
    try:
        if hashlib.sha256(args.reference.read_bytes()).hexdigest() != REFERENCE_SHA256:
            raise ValueError("Reference bytes do not match the profiled Simplify3D 4.0.0 cube")
        reference, candidate = inspect(args.reference), inspect(args.candidate)
        print(json.dumps({"reference_url": REFERENCE_URL, "reference": reference, "candidate": candidate,
                          "scope": "Nominal 20 mm cube, 0.5 mm external bead. Original source mesh unavailable. "
                                   "XY envelope inferred from commanded centerlines and nominal width. "
                                   "Movement estimates include each complete job and exclude thermal waits and homing."},
                         indent=2))
    except (ValueError, RuntimeError, OSError) as error:
        parser.error(str(error))


if __name__ == "__main__":
    main()
