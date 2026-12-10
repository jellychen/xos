"""Estimate linear commanded motion directly from Cartesian G-code."""

from __future__ import annotations

import math
from pathlib import Path

from motion_time import MotionTime
import re


# These outputs have arc fitting disabled. An unsupported motion must fail the comparison.
_WORD = re.compile(r"([A-Z])([+-]?(?:[0-9]+(?:\.[0-9]*)?|\.[0-9]+))")


def motion(file: Path, check_islands: bool = False, *,
           motion_profile: tuple[float, float, float, float] | None = None,
           on_deposit=None) -> dict[str, float]:
    """Integrate emitted linear moves and optionally inspect each deposit with its last comment."""
    planner = MotionTime(motion_profile) if motion_profile is not None else None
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
    comment = ""
    with file.open() as stream:
        for line in stream:
            if on_deposit is not None and line.lstrip().startswith(";"):
                comment = line.lstrip()[1:].strip()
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
            elif command == "G20":
                raise RuntimeError("Motion estimator requires millimeter coordinates")
            elif command == "M200" and any(axis == "D" and float(value) > 0
                                          for axis, value in _WORD.findall(code)):
                raise RuntimeError("Motion estimator requires length-based extrusion")
            elif re.fullmatch(r"T[1-9][0-9]*", command):
                raise RuntimeError("Motion estimator requires one extruder")
            elif command in ("G2", "G3"):
                raise RuntimeError("Motion estimator requires G-code with arc fitting disabled")
            elif planner and command in ("G4", "G28", "M109", "M190", "M400"):
                planner.stop()
                if command == "G28":
                    axes = code.split()[1:]
                    if not axes or any(a.startswith("X") for a in axes):
                        x = 0.0
                    if not axes or any(a.startswith("Y") for a in axes):
                        y = 0.0
                    if not axes or any(a.startswith("Z") for a in axes):
                        z = 0.0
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
                if on_deposit is not None and distance > 0 and amount > 0:
                    on_deposit((x, y, z), (a, b, c), amount, comment)
                if planner:
                    delta = (a-x, b-y, c-z, 0.0) if distance else (0.0, 0.0, 0.0, amount)
                    planner.add(delta, speed / 60.0, amount <= 0)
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
    if planner:
        planner.stop()
        values["acceleration_motion_s"] = planner.elapsed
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
