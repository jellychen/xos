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


def measurement_template(reference: dict, candidate: dict) -> dict:
    """Create unfilled operator records bound to the exact two command files."""
    return {side: {"gcode_sha256": metrics["sha256"], "model": "", "device_id": "",
                   "material": "", "spool_id": "", "nozzle_mm": None, "filament_mm": None,
                   "completed": None, "elapsed_s": None, "consumed_g": None,
                   "x_mm": None, "y_mm": None, "z_mm": None, "surface_notes": ""}
            for side, metrics in (("reference", reference), ("candidate", candidate))}


def physical_pair(data: dict, reference: dict, candidate: dict) -> dict:
    """Separate supplied observations from motion estimates and reject unmatched trials."""
    if not isinstance(data, dict) or set(data) != {"reference", "candidate"}:
        raise ValueError("Expected a reference and a candidate physical print record")
    if reference["sha256"] == candidate["sha256"]:
        raise ValueError("A physical pair needs two different files")
    ids = ("model", "device_id", "material", "spool_id")
    for side, metrics in (("reference", reference), ("candidate", candidate)):
        row = data[side]
        if not isinstance(row, dict) or row.get("gcode_sha256") != metrics["sha256"]:
            raise ValueError(f"{side}: measurements belong to a different G-code file")
        for key in (*ids, "surface_notes"):
            if not isinstance(row.get(key), str) or not row[key].strip():
                raise ValueError(f"{side}: missing {key}")
        if row.get("nozzle_mm") != 0.5 or row.get("filament_mm") != 1.75 or row["material"].upper() != "ABS":
            raise ValueError(f"{side}: expected the archived 0.5 mm nozzle and 1.75 mm ABS process")
        if not isinstance(row.get("completed"), bool):
            raise ValueError(f"{side}: record the print outcome")
        if row["completed"]:
            for key in ("elapsed_s", "consumed_g", "x_mm", "y_mm", "z_mm"):
                value = row.get(key)
                if type(value) not in (int, float) or not math.isfinite(value) or value <= 0:
                    raise ValueError(f"{side}: invalid {key}")
    a, b = data["candidate"], data["reference"]
    for key in ids:
        if a[key].strip() != b[key].strip():
            raise ValueError(f"Unmatched {key} in physical trial")
    result = {"status": "operator_reported", "records": data}
    if a["completed"] and b["completed"]:
        result["candidate_minus_reference"] = {
            "elapsed_s": a["elapsed_s"] - b["elapsed_s"],
            "consumed_g": a["consumed_g"] - b["consumed_g"],
            "worst_dimension_error_mm": max(abs(a[k] - 20) for k in ("x_mm", "y_mm", "z_mm"))
            - max(abs(b[k] - 20) for k in ("x_mm", "y_mm", "z_mm"))}
    else:
        result["status"] = "incomplete_print"
    return result


def main() -> None:
    """Compare explicit files without running or sending any printer commands."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--candidate", type=Path, required=True, help="Export from --calibration-cube")
    parser.add_argument("--reference", type=Path, required=True, help="Original 20mm_cube.gcode from shohei's gist")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--write-template", type=Path, help="Create a blank, file-bound trial form")
    mode.add_argument("--measurements", type=Path, help="Attach operator-reported paired prints")
    args = parser.parse_args()
    try:
        if hashlib.sha256(args.reference.read_bytes()).hexdigest() != REFERENCE_SHA256:
            raise ValueError("Reference bytes do not match the profiled Simplify3D 4.0.0 cube")
        reference, candidate = inspect(args.reference), inspect(args.candidate)
        if args.write_template:
            with args.write_template.open("x", encoding="utf-8") as file:
                json.dump(measurement_template(reference, candidate), file, indent=2)
                file.write("\n")
        trial = {"status": "not_measured"}
        if args.measurements:
            trial = physical_pair(json.loads(args.measurements.read_text(encoding="utf-8")),
                                  reference, candidate)
        delta = {key: candidate["job_motion"][key] - reference["job_motion"][key]
                 for key in ("travel_mm", "acceleration_motion_s", "command_motion_s")}
        delta["body_filament_mm"] = candidate["body_filament_mm"] - reference["body_filament_mm"]
        print(json.dumps({"reference_url": REFERENCE_URL, "reference": reference, "candidate": candidate,
                          "candidate_minus_reference": delta, "physical_trial": trial,
                          "scope": "Nominal 20 mm cube, 0.5 mm external bead. Original source mesh unavailable. "
                                   "XY envelope inferred from commanded centerlines and nominal width. "
                                   "Movement estimates include each complete job and exclude thermal waits and homing. "
                                   "The reference includes a skirt and Z lift. No physical result is inferred."},
                         indent=2, allow_nan=False))
    except (ValueError, RuntimeError, OSError, OverflowError) as error:
        parser.error(str(error))


if __name__ == "__main__":
    main()
