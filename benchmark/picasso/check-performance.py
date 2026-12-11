#!/usr/bin/env python3
"""Repeat native CPU comparisons and enforce the 3x floor per workload and process."""

import argparse
import math
import os
from pathlib import Path
from statistics import median
import subprocess
import sys


def run_suite(command, final_case):
    """Collect one complete run, keeping both the per-case ratios and the exact native verdict."""
    result = subprocess.run(command, capture_output=True, text=True, check=False)
    ratios = {}
    for line in result.stdout.splitlines():
        fields = line.split(" | ")
        ratio = next((field for field in fields if field.startswith("Skia/Picasso ")), None)
        if ratio is None or fields[0] == "Equal-frame aggregate":
            continue
        value = float(ratio.removeprefix("Skia/Picasso ").removesuffix("x"))
        if fields[0] in ratios or not math.isfinite(value) or value < 0:
            raise ValueError(f"Invalid result in {line}")
        ratios[fields[0]] = value
    if result.returncode not in (0, 1) or final_case not in ratios:
        raise RuntimeError(result.stderr.strip() or f"Incomplete benchmark output from {command[0]}")
    return ratios, result.returncode == 0


def main():
    """Alternate suite order and report the full range across independent processes."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("build_dir", type=Path, help="Directory containing both benchmark executables")
    parser.add_argument("--runs", default=5, type=int, help="Independent runs per suite (default 5)")
    parser.add_argument("--font", type=Path, help="TrueType file for a text-enabled reference build")
    args = parser.parse_args()
    if args.runs < 1:
        parser.error("--runs must be positive")
    suffix = ".exe" if os.name == "nt" else ""
    root = args.build_dir.resolve()
    frame = [str(root / ("picasso_frame_bench" + suffix)), "--require-3x"]
    raster = [str(root / ("picasso_skia_bench" + suffix)), "--require-3x"]
    if args.font:
        raster.extend(["--font", str(args.font.resolve())])
    suites = [(frame, "Image grid"), (raster, "Draw changing UTF-8 label" if args.font else "Grayscale image")]
    samples = {}
    passed = True
    for index in range(args.runs):
        current = {}
        for command, final_case in (suites if index % 2 == 0 else reversed(suites)):
            ratios, ok = run_suite(command, final_case)
            current.update(ratios)
            passed = passed and ok
        if samples and current.keys() != samples.keys():
            raise RuntimeError("The set of enabled workloads changed between runs")
        for case, ratio in current.items():
            samples.setdefault(case, []).append(ratio)
    for case, values in samples.items():
        print(f"{case} | median {median(values):.3f}x | min {min(values):.3f}x | max {max(values):.3f}x")
    print(f"{len(samples)} workloads, {args.runs} processes per suite, 3x floor {'passed' if passed else 'failed'}")
    return 0 if passed else 1


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (OSError, RuntimeError, ValueError) as exc:
        sys.exit(str(exc))
