"""Compare a benchmark fixture against an independently exported Cartesian G-code file."""

from __future__ import annotations

import argparse
import hashlib
import json
import math
from pathlib import Path

from gcode_motion import motion


def compare(args: argparse.Namespace) -> dict:
    """Check the source mesh and report material and commanded motion for both programs."""
    cases = [json.loads(line) for line in args.candidate_metrics.read_text().splitlines() if line.strip()]
    rows = [row for row in cases if row["case"] == args.case]
    if len(rows) != 1:
        raise ValueError(f"Expected exactly one candidate measurement for {args.case}")
    case = rows[0]
    mesh = (args.candidate_dir / f"{args.case}.stl").read_bytes()
    if mesh != args.reference_stl.read_bytes():
        raise ValueError("Reference STL differs from the candidate fixture")

    profile = tuple(args.motion_profile) if args.motion_profile is not None else None
    candidate = motion(args.candidate_dir / f"{args.case}.gcode", motion_profile=profile)
    reference = motion(args.reference_gcode, motion_profile=profile)
    if not (0.5 <= args.filament_diameter <= 4.0):
        raise ValueError("Filament diameter must be between 0.5 and 4 mm")
    area = math.pi * (args.filament_diameter / 2) ** 2
    support = args.reference_support_mm3
    if support is None:
        support = args.reference_support_filament_mm * area
    candidate_total = candidate["filament_mm"] * area
    reference_total = reference["filament_mm"] * area
    if not math.isclose(candidate_total, case["support_mm3"] + case["model_mm3"],
                        abs_tol=0.01, rel_tol=0.002):
        raise ValueError("Candidate G-code extrusion disagrees with candidate material or filament diameter")
    if not (0 <= support <= reference_total + 0.01 and reference_total > 0):
        raise ValueError("Reference support material must be within the measured total extrusion")

    report = {
        "case": args.case,
        "stl_sha256": hashlib.sha256(mesh).hexdigest(),
        "filament_diameter_mm": args.filament_diameter,
        "candidate": {
            "automatic_supports": case["automatic_supports"],
            "support_contacts": case["support_contacts"],
            "support_mm3": case["support_mm3"],
            "depositing_motion_mm3": candidate_total,
            "motion": candidate,
        },
        "reference": {
            "name": args.reference_name,
            "gcode_sha256": hashlib.sha256(args.reference_gcode.read_bytes()).hexdigest(),
            "support_mm3": support,
            "depositing_motion_mm3": reference_total,
            "motion": reference,
        },
        "candidate_minus_reference": {
            "support_mm3": case["support_mm3"] - support,
            "depositing_motion_mm3": candidate_total - reference_total,
            "command_motion_s": candidate["command_motion_s"] - reference["command_motion_s"],
        },
        "scope": "Single-extruder linear G-code, matched mesh bytes, caller-matched printer and process. "
                 "Commanded motion excludes acceleration, heating and cooling waits. "
                 "Reference support includes both ordinary and dense interfaces.",
    }
    if profile is not None:
        report["motion_profile"] = dict(zip(("print_mm_s2", "travel_mm_s2", "retract_mm_s2", "junction_mm"), profile))
        report["candidate_minus_reference"]["acceleration_motion_s"] = candidate["acceleration_motion_s"] - reference["acceleration_motion_s"]
        report["scope"] += " Acceleration motion uses the supplied common profile, zero-origin homing, and excludes thermal waits and homing time. Firmware-specific acceleration commands are not applied."
    return report


def main() -> int:
    """Read paired files and emit a JSON report or a concise input error."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--case", default="cantilever")
    parser.add_argument("--candidate-dir", required=True, type=Path)
    parser.add_argument("--candidate-metrics", required=True, type=Path, help="Candidate exporter JSON lines")
    parser.add_argument("--reference-stl", required=True, type=Path, help="Original STL loaded by the reference")
    parser.add_argument("--reference-gcode", required=True, type=Path)
    parser.add_argument("--reference-name", required=True)
    parser.add_argument("--filament-diameter", type=float, default=1.75)
    parser.add_argument("--motion-profile", type=float, nargs=4, metavar=("PRINT", "TRAVEL", "RETRACT", "JUNCTION"),
                        help="Estimate both files with common accelerations (mm/s²) and junction deviation (mm)")
    material = parser.add_mutually_exclusive_group(required=True)
    material.add_argument("--reference-support-mm3", type=float)
    material.add_argument("--reference-support-filament-mm", type=float,
                          help="Support and dense support combined from reference preview statistics")
    args = parser.parse_args()
    if Path(args.case).name != args.case or args.case in ("", ".", ".."):
        parser.error("--case must be a fixture name")
    try:
        print(json.dumps(compare(args), indent=2))
    except (OSError, ValueError, KeyError, RuntimeError) as error:
        parser.error(str(error))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
