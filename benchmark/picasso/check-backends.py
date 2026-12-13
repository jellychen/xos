#!/usr/bin/env python3
"""Compare CPU against Cairo and Skia and GPU against Skia on the same host."""

import argparse
import csv
import math
from pathlib import Path
import re
from statistics import median
import subprocess
import sys


def cpu_ratios(output, streaming):
    """Read every reference independently so a fast renderer cannot hide a slow case."""
    rows = {}
    for sample in csv.DictReader(output.splitlines()):
        mode = "streaming" if streaming else "retained" if sample["retained"] == "1" else "rebuilt"
        case = f'{sample["shape"]} aa={sample["aa"]} {mode}'
        for reference in ("skia", "cairo"):
            if ("CPU", reference, case) in rows:
                raise ValueError(f"Duplicate CPU measurement {case}")
            rows["CPU", reference, case] = float(sample[reference + "_ratio"])
    if len(rows) != (20 if streaming else 40):
        raise ValueError("Incomplete CPU matrix")
    return rows


def device_ratios(output, varying=False):
    """Include every timed effect, region, CPU path and GPU completion measurement."""
    rows = {}

    def record(device, reference, case, value):
        """Reject duplicates before they can overwrite a slow measurement."""
        key = device, reference, case
        if key in rows:
            raise ValueError(f"Duplicate measurement {key}")
        rows[key] = float(value)

    for line in output.splitlines():
        paired = re.match(r"(effect=\S+|regions=\d+ alpha=\d+ alternate=[01]) ", line)
        if paired:
            times = re.findall(r" (cpu|gpu)_us=[\d.]+/[\d.]+ ratio=([\d.]+)x", line)
            if [name for name, _ in times] != ["cpu", "gpu"]:
                raise ValueError(f"Incomplete pair {line}")
            for name, value in times:
                record(name.upper(), "skia", paired[1], value)
            continue
        path = re.match(r"(paths=\d+ aa=[01]) (Skia|Cairo) CPU .* ratio=([\d.]+)x$", line)
        if path:
            record("CPU", path[2].lower(), path[1], path[3])
            continue
        case = re.search(r"batch=\d+ (?:paths=\d+ aa=\d|rects=\d+ alpha=\d+)", line)
        ratio = re.search(r" ratio=([\d.]+)x$", line)
        if case and ratio and "Skia GPU" in line:
            record("GPU", "skia", case.group(), ratio[1])
    groups = {"effect=": 26, "regions=": 16, "paths=": 4, "batch=": 12}
    if varying:
        groups = {"effect=": 26, "regions=": 0, "paths=": 0, "batch=": 0}
    for prefix, expected in groups.items():
        if sum(case.startswith(prefix) for _, _, case in rows) != expected:
            raise ValueError(f"Incomplete measurement group {prefix}")
    if not re.search(r"^minimum_ratio=[\d.]+x target_3x=(pass|fail)$", output, re.MULTILINE):
        raise ValueError("Missing device benchmark verdict")
    if varying:
        return {(device, ref, "vary " + case): ratio
                for (device, ref, case), ratio in rows.items()}
    return rows


def measure(root, output, name, iteration, mode):
    """Save the native verdict and every sample even on a missed performance target."""
    command = [str(root / name), "--require-3x"]
    if mode:
        command.append("--" + mode)
    result = subprocess.run(command, capture_output=True, text=True, check=False)
    suffix = "-" + mode if mode else ""
    log = output / f"{name}{suffix}-{iteration}.txt"
    log.write_text(result.stdout + result.stderr, encoding="utf-8")
    if result.returncode not in (0, 1):
        raise RuntimeError(f"Benchmark failed, see {log}")
    if name == "picasso_cpu_comparison":
        rows = cpu_ratios(result.stdout, mode == "streaming")
    else:
        rows = device_ratios(result.stdout, mode == "vary-effects")
    if not all(math.isfinite(value) and value > 0 for value in rows.values()):
        raise ValueError(f"Invalid timing in {log}")
    return rows, result.returncode == 0


def main():
    """Alternate CPU and GPU suite order and check the requested speedup for every sample."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("build_dir", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--runs", type=int, default=3)
    parser.add_argument("--vary-effects", action="store_true",
                        help="also require all 26 dynamic CPU and GPU effect measurements")
    parser.add_argument("--target", type=int, choices=(3, 10), default=10,
                        help="minimum ratio required on every run, default 10")
    args = parser.parse_args()
    if args.runs <= 0:
        parser.error("--runs must be positive")
    args.output.mkdir(parents=True, exist_ok=True)
    root = args.build_dir.resolve()
    samples = {}
    passed = True
    suites = [("picasso_cpu_comparison", ""), ("picasso_cpu_comparison", "streaming"),
              ("picasso-xpu-comparison", "")]
    if args.vary_effects:
        suites.append(("picasso-xpu-comparison", "vary-effects"))
    for iteration in range(1, args.runs + 1):
        for name, mode in suites:
            ratios, ok = measure(root, args.output, name, iteration, mode)
            passed = passed and ok and all(value >= args.target for value in ratios.values())
            for key, value in ratios.items():
                samples.setdefault(key, []).append(value)
        suites.reverse()
    if args.vary_effects:
        expected = {(device, ref, "vary " + case)
                    for device, ref, case in samples if case.startswith("effect=")}
        if expected != {key for key in samples if key[2].startswith("vary ")}:
            raise ValueError("Dynamic effects differ from the translation suite")
    with (args.output / "ratios.csv").open("w", newline="", encoding="utf-8") as stream:
        writer = csv.writer(stream)
        writer.writerow(["device", "reference", "case", "minimum", "median", "maximum"])
        for key, values in sorted(samples.items()):
            if len(values) != args.runs:
                raise ValueError(f"Inconsistent repetitions for {key}")
            writer.writerow([*key, min(values), median(values), max(values)])
    print(f"{len(samples)} comparisons, {args.runs} runs, "
          f"{args.target}x gate {'passed' if passed else 'failed'}")
    return 0 if passed else 1


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (KeyError, OSError, RuntimeError, ValueError) as error:
        print(error, file=sys.stderr)
        sys.exit(2)
