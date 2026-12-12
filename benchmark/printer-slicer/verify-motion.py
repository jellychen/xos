"""Verify public time estimates and extrusion metrics against emitted G-code."""

import json
import math
from pathlib import Path
import runpy
import subprocess
import sys
import tempfile

from gcode_motion import motion


def verify_cube(path: Path) -> None:
    """Check the matched command envelope and validate the offline measurement importer."""
    module = runpy.run_path(str(Path(__file__).with_name("compare-calibration-cube.py")))
    candidate = module["inspect"](path)
    if (candidate["layers"] != 81 or candidate["first_z_mm"] != 0.225
            or candidate["last_z_mm"] != 20.0 or candidate["x_envelope_range_mm"] != [20.0, 20.0]
            or candidate["y_envelope_range_mm"] != [20.0, 20.0]):
        raise ValueError("Unexpected calibration cube dimensions")
    if (candidate["job_motion"]["travel_mm"] >= 2000
            or candidate["job_motion"]["acceleration_motion_s"] >= 1352.65
            or not 1300 <= candidate["body_filament_mm"] < 1494.83):
        raise ValueError("Check the continuous fill, cooling and cube travel regression")

    # Synthetic operator values exercise the validator only. Never write them to a report.
    reference = {"sha256": module["REFERENCE_SHA256"]}
    trial = module["measurement_template"](reference, candidate)
    compare = module["physical_pair"]
    for row in trial.values():
        row.update(model="test", device_id="1", material="ABS", spool_id="A", nozzle_mm=0.5,
                   filament_mm=1.75, completed=True, elapsed_s=100, consumed_g=5,
                   x_mm=20, y_mm=20, z_mm=20, surface_notes="test only")
    if compare(trial, reference, candidate)["candidate_minus_reference"]["consumed_g"] != 0:
        raise ValueError("Incorrect measurement delta")
    for field, value in (("spool_id", "B"), ("device_id", ""), ("device_id", "2"),
                         ("gcode_sha256", "changed"), ("x_mm", math.nan)):
        bad = dict(trial, candidate={**trial["candidate"], field: value})
        try:
            compare(bad, reference, candidate)
        except ValueError:
            continue
        raise ValueError(f"Invalid physical trial accepted for {field}")
    trial["candidate"]["completed"] = False
    if "candidate_minus_reference" in compare(trial, reference, candidate):
        raise ValueError("Failed print was compared as complete")


def verify_tapers(exporter: str, directory: Path) -> None:
    """Check the motion and filament saved by a fixed-contact taper against actual machine commands."""
    result = subprocess.run([exporter, "--taper-replay", str(directory)], check=True,
                            stdout=subprocess.PIPE, text=True)
    seen = set()
    for line in result.stdout.splitlines():
        row = dict(field.split("=") for field in line.split())
        scale = int(row["bracket_scale"])
        seen.add(scale)
        runs = {}
        for mode in ("full", "balanced"):
            run = motion(directory / f"{mode}-{scale}.gcode", motion_profile=(1000, 2000, 1000, 0.02))
            runs[mode] = run
            if not math.isclose(run["acceleration_motion_s"], float(row[mode + "_s"]), abs_tol=0.001):
                raise ValueError(f"Bracket {scale} {mode} estimate differs from emitted G-code")
        saved = (runs["full"]["filament_mm"] - runs["balanced"]["filament_mm"]) * math.pi * (1.75 / 2) ** 2
        if saved <= 0 or not math.isclose(saved, float(row["full_mm3"]) - float(row["balanced_mm3"]), abs_tol=0.001):
            raise ValueError(f"Bracket {scale} material saving differs from emitted G-code")
        if runs["balanced"]["acceleration_motion_s"] > runs["full"]["acceleration_motion_s"]:
            raise ValueError(f"Bracket {scale} became slower")
    if seen != {1, 3}:
        raise ValueError("Missing a matched support comparison")
    print("Verified two pairs of full and balanced support jobs")


def verify_tree(exporter: str, directory: Path) -> None:
    """Reconstruct nine stems from machine coordinates, using the known centered test part."""
    result = subprocess.run([exporter, str(directory)], check=True, stdout=subprocess.PIPE, text=True)
    seen = set()
    for line in result.stdout.splitlines():
        row = dict(field.split("=") for field in line.split())
        name = row["case"]
        seen.add(name)
        paths = {}
        points = []
        filament = 0.0

        def collect(start, end, amount, _comment):
            nonlocal filament
            # Below the roof the model occupies X 103..106 mm. The remaining
            # extrusion is the tube array, separated from the part by 0.35 mm.
            if end[2] > 29.8 or max(start[0], end[0]) <= 106:
                return
            if min(start[0], end[0]) < 106.35 - 1e-5 or (points and points[-1] != start):
                raise ValueError(f"{name}: broken support loop or model collision")
            filament += amount
            if not points:
                points.append(start)
            points.append(end)
            if points[0] != end:
                return
            points.pop()
            count = len(points)
            center = tuple(sum(p[i] for p in points) / count for i in range(2))
            key = tuple(round(v, 4) for v in center)
            radii = [math.dist(p[:2], center) for p in points]
            if count < 12 or max(radii) - min(radii) > 0.00003:
                raise ValueError(f"{name}: malformed support tube at {end[2]}")
            layer = paths.setdefault(end[2], {})
            if key in layer:
                raise ValueError(f"{name}: duplicate support tube")
            layer[key] = math.fsum(radii) / count + 0.225
            points.clear()

        run = motion(directory / f"{name}.gcode", motion_profile=(1000, 2000, 1000, 0.02),
                     on_deposit=collect)
        if points or set(paths) != {i / 5 for i in range(1, 150)} or len(paths[0.2]) != 9:
            raise ValueError(f"{name}: incomplete tube array")
        displacement = dict.fromkeys(paths[0.2], 0.0)
        for z, layer in paths.items():
            if layer.keys() != displacement.keys():
                raise ValueError(f"{name}: disconnected stem at {z}")
            for center, radius in layer.items():
                if any(math.dist(center, other) < radius + r
                       for other, r in layer.items() if center != other):
                    raise ValueError(f"{name}: overlapping tube at {z}")
                inertia = math.pi * (radius ** 4 - (radius - 0.45) ** 4) / 4
                displacement[center] += 0.03 * ((30 - z) ** 3 - (29.8 - z) ** 3) / (2400 * inertia)
        worst = max(displacement.values())
        volume = filament * math.pi * 0.875 ** 2
        seconds = run["acceleration_motion_s"]
        if worst > float(row["limit_mm"]) or not math.isclose(
                worst, float(row["worst_mm"]), abs_tol=1e-6):
            raise ValueError(f"{name}: replay displacement differs from planned displacement")
        # At most half of one seven-decimal filament step per continuous wall.
        volume_tolerance = len(paths) * len(displacement) * 0.5e-7 * math.pi * 0.875 ** 2
        if not math.isclose(volume, float(row["support_mm3"]), abs_tol=volume_tolerance):
            raise ValueError(f"{name}: support extrusion differs from planned volume")
        if not math.isclose(seconds, float(row["motion_s"]), abs_tol=0.001):
            raise ValueError(f"{name}: replay took {seconds} s")
        print(f"{name}: {volume:.5f} mm³, {seconds:.5f} s, {worst:.9f} mm")
    if seen != {"tree-matched", "tree-nominal", "tree-tight"}:
        raise ValueError("Missing tree replay case")


def main(exporter: str, support_exporter: str | None = None, tree_exporter: str | None = None) -> None:
    """Export the comparison corpus, then replay the actual moves with independent lookahead."""
    with tempfile.TemporaryDirectory() as scratch:
        result = subprocess.run([exporter, scratch, "--automatic-supports"], check=True,
                                stdout=subprocess.PIPE, text=True)
        cases = [json.loads(line) for line in result.stdout.splitlines()]
        cube = subprocess.run([exporter, scratch, "--calibration-cube"], check=True,
                              stdout=subprocess.PIPE, text=True)
        cases.append(json.loads(cube.stdout))
        verify_cube(Path(scratch) / "calibration-cube.gcode")
        if len(cases) < 2:
            raise ValueError("The exporter produced an incomplete comparison corpus")
        for case in cases:
            name = case["case"]
            measured = motion(Path(scratch) / f"{name}.gcode", motion_profile=(1000, 2000, 1000, 0.02))
            seconds = measured["acceleration_motion_s"]
            volume = measured["filament_mm"] * math.pi * (1.75 / 2) ** 2
            # Text export rounds XY, feed and E. Allow accumulated rounding on long jobs.
            if not math.isclose(seconds, case["motion_estimate_s"], abs_tol=0.001, rel_tol=1e-6):
                raise ValueError(f"{name}: replay took {seconds} s, API returned {case['motion_estimate_s']} s")
            if not math.isclose(volume, case["model_mm3"] + case["support_mm3"], abs_tol=0.01, rel_tol=0.002):
                raise ValueError(f"{name}: G-code extrusion differs from planned model and support material")
        print(f"Verified time and deposited material for {len(cases)} exported jobs")
        if support_exporter:
            verify_tapers(support_exporter, Path(scratch))
        if tree_exporter:
            verify_tree(tree_exporter, Path(scratch))


if __name__ == "__main__":
    main(*sys.argv[1:])
