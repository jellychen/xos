"""Verify public time estimates and extrusion metrics against emitted G-code."""

import json
import math
from pathlib import Path
import subprocess
import sys
import tempfile

from gcode_motion import motion


def main(exporter: str) -> None:
    """Export the comparison corpus, then replay the actual moves with independent lookahead."""
    with tempfile.TemporaryDirectory() as scratch:
        result = subprocess.run([exporter, scratch, "--automatic-supports"], check=True,
                                stdout=subprocess.PIPE, text=True)
        cases = [json.loads(line) for line in result.stdout.splitlines()]
        cube = subprocess.run([exporter, scratch, "--calibration-cube"], check=True,
                              stdout=subprocess.PIPE, text=True)
        cases.append(json.loads(cube.stdout))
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


if __name__ == "__main__":
    main(sys.argv[1])
