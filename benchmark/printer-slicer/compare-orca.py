"""Run paired OrcaSlicer and printer-slicer fixtures and retain material and coverage results."""

from __future__ import annotations

import argparse
import json
import math
from pathlib import Path
import re
import statistics
import subprocess
import tempfile
import time
from typing import Any


def run_cli(command: list[str], directory: Path) -> tuple[str, float]:
    """Run one local CLI invocation and record cold process wall time."""
    start = time.perf_counter()
    process = subprocess.run(
        command, cwd=directory, text=True, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
        timeout=120, check=False,
    )
    elapsed = (time.perf_counter() - start) * 1000
    (directory / "stdout.txt").write_text(process.stdout)
    (directory / "stderr.txt").write_text(process.stderr)
    if process.returncode:
        detail = (process.stderr or process.stdout).strip()
        raise RuntimeError(f"{command[0]} exited {process.returncode}: {detail[-1500:]}")
    return process.stdout, elapsed


def orca_options(supports: bool) -> list[str]:
    """Declare the shared process settings explicitly, keeping baseline validation enabled."""
    values: dict[str, str | int | float] = {
        "layer-height": 0.2,
        "initial-layer-print-height": 0.2,
        "line-width": 0.45,
        "initial-layer-line-width": 0.45,
        "outer-wall-line-width": 0.45,
        "inner-wall-line-width": 0.45,
        "sparse-infill-line-width": 0.45,
        "internal-solid-infill-line-width": 0.45,
        "top-surface-line-width": 0.45,
        "wall-loops": 2,
        "top-shell-layers": 3,
        "bottom-shell-layers": 3,
        "sparse-infill-density": "18%",
        "sparse-infill-pattern": "rectilinear",
        "infill-direction": 45,
        "skirt-loops": 0,
        "brim-type": "no_brim",
        "wall-generator": "arachne",
        "outer-wall-speed": 25,
        "inner-wall-speed": 50,
        "sparse-infill-speed": 50,
        "internal-solid-infill-speed": 50,
        "top-surface-speed": 50,
        "initial-layer-speed": 25,
        "initial-layer-infill-speed": 25,
        "travel-speed": 130,
        "bridge-speed": 23,
        "support-speed": 50,
        "support-interface-speed": 50,
        "filament-max-volumetric-speed": 10,
        "filament-flow-ratio": 1,
        "enable-support": int(supports),
        "support-threshold-angle": 45,
        "support-top-z-distance": 0.2,
        "support-object-xy-distance": 0.35,
        "support-interface-top-layers": 2,
        "machine-start-gcode": "G90",
        "machine-end-gcode": "M104 S0",
        "layer-change-gcode": "G92 E0",
    }
    return [f"--{key}={value}" for key, value in values.items()]


def verify_profile(file: Path, support: bool) -> None:
    """Reject runs if one of the principal settings differs from the requested comparison."""
    settings = json.loads(file.read_text())
    expected = {
        "layer_height": 0.2,
        "initial_layer_print_height": 0.2,
        "wall_loops": 2,
        "top_shell_layers": 3,
        "bottom_shell_layers": 3,
        "line_width": 0.45,
        "enable_support": int(support),
        "skirt_loops": 0,
        "outer_wall_speed": 25,
        "inner_wall_speed": 50,
        "initial_layer_speed": 25,
        "travel_speed": 130,
        "bridge_speed": 23,
    }
    for key, value in expected.items():
        actual = settings[key]
        if isinstance(actual, list):
            actual = actual[0] if len(actual) == 1 else None
        if actual is None or float(actual) != value:
            raise RuntimeError(f"OrcaSlicer effective setting differs: {key}={settings[key]}")
    if settings["sparse_infill_density"] != "18%":
        raise RuntimeError("OrcaSlicer effective infill density differs")


def read_orca(file: Path) -> dict[str, Any]:
    """Normalize material volume and model-bearing layers from OrcaSlicer statistics."""
    data = json.loads(file.read_text())
    summary = data["summary"]
    filaments = summary["filaments"]
    model_layers = sum(
        any(value["volume"] > 0 and name.lower() not in ("skirt", "brim")
            and not name.lower().startswith("support")
            for name, value in layer["features"].items())
        for layer in data["layers"]
    )
    features = summary["features"]
    return {
        "generator": data["generator"],
        "layers": summary["layer_count"],
        "model_layers": model_layers,
        "model_mm3": sum(row["model"]["volume"] for row in filaments),
        "support_mm3": sum(row["support"]["volume"] for row in filaments),
        "bridge_mm3": sum(value["volume"] for name, value in features.items()
                          if name.lower() == "bridge"),
    }


# These outputs have arc fitting disabled. An unsupported motion must fail the comparison.
_WORD = re.compile(r"([A-Z])([+-]?(?:[0-9]+(?:\.[0-9]*)?|\.[0-9]+))")


def motion(file: Path, check_islands: bool = False) -> dict[str, float]:
    """Integrate linear move lengths at emitted feed rates, excluding acceleration and warmup."""
    x = y = z = extruder = speed = 0.0
    absolute_xyz = True
    absolute_e = True
    printed = False
    deposited_x: dict[float, list[tuple[float, float]]] = {}
    values = {
        "extrusion_mm": 0.0,
        "travel_mm": 0.0,
        "extrusion_s": 0.0,
        "travel_s": 0.0,
        "retract_s": 0.0,
        "filament_mm": 0.0,
    }
    with file.open() as stream:
        for line in stream:
            code = line.split(";", 1)[0].strip()
            if not code:
                continue
            command = code.split(None, 1)[0]
            if command == "G90":
                absolute_xyz = True
            elif command == "G91":
                absolute_xyz = False
            elif command == "M82":
                absolute_e = True
            elif command == "M83":
                absolute_e = False
            elif command in ("G2", "G3"):
                raise RuntimeError("Motion estimator requires G-code with arc fitting disabled")
            elif command == "G92":
                axes = {axis: float(value) for axis, value in _WORD.findall(code)}
                x = axes.get("X", x)
                y = axes.get("Y", y)
                z = axes.get("Z", z)
                extruder = axes.get("E", extruder)
            elif command in ("G0", "G1"):
                axes = {axis: float(value) for axis, value in _WORD.findall(code)}
                if absolute_xyz:
                    a, b, c = axes.get("X", x), axes.get("Y", y), axes.get("Z", z)
                else:
                    a, b, c = x + axes.get("X", 0.0), y + axes.get("Y", 0.0), z + axes.get("Z", 0.0)
                amount = axes.get("E", extruder) - extruder if absolute_e else axes.get("E", 0.0)
                extruder += amount
                speed = axes.get("F", speed)
                distance = math.dist((a, b, c), (x, y, z))
                if check_islands and distance > 0.0 and amount > 0.0 and z == c:
                    deposited_x.setdefault(z, []).append((min(x, a), max(x, a)))
                x, y, z = a, b, c
                if speed <= 0.0:
                    continue
                if distance > 0.0 and amount > 0.0:
                    printed = True
                    values["extrusion_mm"] += distance
                    values["extrusion_s"] += distance * 60.0 / speed
                    values["filament_mm"] += amount
                elif printed and distance > 0.0:
                    values["travel_mm"] += distance
                    values["travel_s"] += distance * 60.0 / speed
                elif printed and amount != 0.0:
                    values["retract_s"] += abs(amount) * 60.0 / speed
    values["command_motion_s"] = values["extrusion_s"] + values["travel_s"] + values["retract_s"]
    if check_islands:
        double_island_layers = 0
        for intervals in deposited_x.values():
            right = -math.inf
            groups = 0
            for left, end in sorted(intervals):
                groups += left > right + 0.45
                right = max(right, end)
            double_island_layers += groups == 2
        values["two_island_layers"] = double_island_layers
    return values


def assess(candidate: dict[str, Any], baseline: dict[str, Any]) -> list[str]:
    """Flag missing or unresolved model geometry and absent expected support or bridging."""
    gaps = []
    if not candidate["paths"] or not candidate["model_layers"]:
        gaps.append("no_candidate_model_paths")
    if candidate["unresolved"]:
        gaps.append("candidate_unresolved_walls")
    if candidate["model_layers"] != baseline["model_layers"]:
        gaps.append("model_layer_count_differs")
    if candidate["case"] == "bridge" and not candidate["bridge_mm3"]:
        gaps.append("candidate_missing_bridge")
    if candidate["support_enabled"] and not candidate["support_mm3"]:
        gaps.append("candidate_missing_support")
    return gaps


def compare(orca: Path, candidate: Path, output: Path, repeat: int,
            automatic_supports: bool = False) -> list[dict[str, Any]]:
    """Slice all fixtures and save settings, logs, and raw measurement files."""
    candidate_dir = output / "candidate"
    candidate_dir.mkdir()
    command = [str(candidate.resolve()), str(candidate_dir)]
    if automatic_supports:
        command.append("--automatic-supports")
    measurements, _ = run_cli(command, candidate_dir)
    items = [json.loads(line) for line in measurements.splitlines()]
    if not items:
        raise RuntimeError("Candidate fixture exporter did not produce measurements")
    datadir = output / "orca-profile"
    datadir.mkdir()
    rows = []
    for item in items:
        name = item["case"]
        supports = item["support_enabled"]
        check_islands = name == "mixed-thin-islands"
        totals: list[float] = []
        motions: list[dict[str, float]] = []
        versions = []
        for i in range(repeat):
            target = output / f"{name}-orca-{i + 1}"
            target.mkdir()
            command = [
                str(orca.resolve()), "--datadir", str(datadir), "--slice", "0",
                "--arrange", "1", "--orient", "0", "--allow-rotations=0",
                *orca_options(supports), "--outputdir", str(target), "--export-statistics",
                "--export-settings", str(target / "effective.json"),
                str(candidate_dir / f"{name}.stl"),
            ]
            _, elapsed = run_cli(command, target)
            verify_profile(target / "effective.json", supports)
            versions.append(read_orca(target / "plate_1.statistics.json"))
            totals.append(elapsed)
            motions.append(motion(target / "plate_1.gcode", check_islands))
        baseline = versions[0]
        if any(other != baseline for other in versions[1:]):
            raise RuntimeError(f"{name}: OrcaSlicer changed its material or layer results across repeats")
        ours = item["model_mm3"] + item["support_mm3"]
        theirs = baseline["model_mm3"] + baseline["support_mm3"]
        candidate_motion = motion(candidate_dir / f"{name}.gcode", check_islands)
        filament_volume = candidate_motion["filament_mm"] * math.pi * (1.75 / 2) ** 2
        if not math.isclose(filament_volume, ours, rel_tol=0.002, abs_tol=0.01):
            raise RuntimeError(f"{name}: encoded extrusion disagrees with candidate volume")
        reference_motion = statistics.median(move["command_motion_s"] for move in motions)
        geometry_flags = assess(item, baseline)
        if check_islands:
            baseline["two_island_layers"] = [move["two_island_layers"] for move in motions]
            if candidate_motion["two_island_layers"] != item["model_layers"]:
                geometry_flags.append("candidate_missing_island")
            if any(count != baseline["model_layers"] for count in baseline["two_island_layers"]):
                geometry_flags.append("orca_missing_island")
        material_difference = ours - theirs
        motion_difference = candidate_motion["command_motion_s"] - reference_motion
        efficiency_flags = []
        if material_difference >= 0.0:
            efficiency_flags.append("material_not_reduced")
        if motion_difference >= 0.0:
            efficiency_flags.append("command_motion_not_reduced")
        row = {
            "case": name,
            "candidate": item,
            "orca": baseline,
            "orca_process_ms_median": statistics.median(totals),
            "material_difference_mm3": material_difference,
            "candidate_motion": candidate_motion,
            "orca_command_motion_s_median": reference_motion,
            "command_motion_difference_s": motion_difference,
            "geometry_flags": geometry_flags,
            "efficiency_flags": efficiency_flags,
        }
        rows.append(row)
        print(json.dumps(row, ensure_ascii=False), flush=True)
    (output / "comparison.json").write_text(json.dumps(rows, indent=2) + "\n")
    return rows


def main() -> int:
    """Run the comparison in a temporary directory unless persistent artifacts were requested."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--orca", type=Path, required=True)
    parser.add_argument("--candidate", type=Path, required=True)
    parser.add_argument("--output", type=Path, help="New directory for raw outputs and the report")
    parser.add_argument("--repeat", type=int, default=3)
    parser.add_argument("--automatic-supports", action="store_true",
                        help="Use regional automatic supports on the candidate cantilever")
    args = parser.parse_args()
    if not 1 <= args.repeat <= 20:
        parser.error("--repeat must be between 1 and 20")
    for path in (args.orca, args.candidate):
        if not path.is_file():
            parser.error(f"executable not found: {path}")
    if args.output:
        output = args.output.resolve()
        output.mkdir()
        rows = compare(args.orca, args.candidate, output, args.repeat, args.automatic_supports)
    else:
        with tempfile.TemporaryDirectory(prefix="printer-slicer-compare-") as directory:
            rows = compare(args.orca, args.candidate, Path(directory), args.repeat, args.automatic_supports)
    return int(any(row["geometry_flags"] or row["efficiency_flags"] for row in rows))


if __name__ == "__main__":
    raise SystemExit(main())
