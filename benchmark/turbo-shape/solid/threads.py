"""Compare SolidCore thread catalogue, fits, drills and cutters in independent processes."""

import argparse
import hashlib
import json
import math
from pathlib import Path
import random
import statistics
import struct
import subprocess
import time


def samples(count):
    rng = random.Random(45702)
    for i in range(count):
        d = 10 ** rng.uniform(-2, 4)
        p = d * rng.uniform(0.004, 1.15)
        angle = rng.uniform(13, 97)
        yield f"{i % 6} {d} {p} {angle} {rng.uniform(-.4, 1.25)}\n"


def run(executable, mode, data=""):
    return subprocess.check_output([executable, mode], text=True, input=data)


def compare(label, expected, actual, numeric=False):
    count = 0
    for i, (left, right) in enumerate(zip(expected, actual, strict=True)):
        if numeric and left != "-" and right != "-":
            a, b = left.split(), right.split()
            for j, (v, w) in enumerate(zip(a, b, strict=True)):
                if struct.pack("<d", float(v)) != struct.pack("<d", float(w)):
                    raise ValueError(f"{label} row {i} field {j}: {v} vs {w}")
                count += 1
        elif left != right:
            raise ValueError(f"{label} row {i}: {left[:120]} vs {right[:120]}")
    return count


def check_sections(rows, values):
    checked = 0
    for raw, line in zip(rows, values, strict=True):
        name, query, _ = raw.split("\t")
        v = list(map(float, line.split()))
        if not all(map(math.isfinite, v)) or not 0 < v[0] < v[1]:
            raise ValueError(f"invalid radial span or non-finite field in {name}")
        if len(v) == 2:
            continue
        if len(v) != 30 or (v[6] > v[4]) != query.startswith("1") or v[6] == v[4]:
            raise ValueError(f"incorrect radial direction in {name}")
        points = list(zip(v[-8::2], v[-7::2]))
        area = sum(x * b - y * a for (x, y), (a, b) in zip(points, points[1:] + points[:1]))
        if len(set(points)) != 4 or min(x for x, _ in points) <= 0 or area <= 0:
            raise ValueError(f"collapsed or reversed cutter in {name}")
        if v[7] <= 0 or v[21] <= 0 or v[20] != 2 * v[4]:
            raise ValueError(f"invalid engagement or crest in {name}")
        checked += 1
    return checked


def measure(binary, mode, data, expected):
    times = []
    for _ in range(3):
        start = time.perf_counter()
        output = run(binary, mode, data)
        times.append(1000 * (time.perf_counter() - start))
        compare(mode, expected, output.splitlines())
    return round(statistics.median(times), 3)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("native", "rust", "out"):
        parser.add_argument("--" + name, type=Path, required=True)
    parser.add_argument("--replay", type=Path, action="append", default=[])
    parser.add_argument("--timings", type=Path)
    args = parser.parse_args()

    cases = run(args.rust, "--cases").splitlines()
    series = run(args.rust, "--series").splitlines()
    fits = run(args.rust, "--fits").splitlines()
    custom = "".join(samples(24000))
    rows = run(args.rust, "--custom", custom).splitlines()
    labels = [r.split("\t")[1] for r in rows if r.startswith("name\t")]
    extra = [r for r in rows if not r.startswith("name\t")]
    if len(labels) != 24000 or len(extra) != len(labels) - labels.count("-"):
        raise ValueError("custom replay dropped an input")
    drills = run(args.rust, "--drills", "".join(r.split("\t")[0] + "\n" for r in extra)).splitlines()
    if len(series) != 2297 or len(cases) != 19763 or len(fits) != 5152 or len(drills) != len(extra) + 2234:
        raise ValueError("unexpected reference scope, check the SolidCore revision")
    results = {"listed": 2204, "items": 31, "custom": len(labels), "custom_accepted": len(extra),
               "basic": sum(len(r.split("\t")[1].split()) == 2 for r in cases),
               "explicit_limits": sum(len(r.split("\t")[1].split()) == 8 for r in cases),
               "replays": 1 + len(args.replay)}
    answers = [row.rsplit("\t", 1)[1] for row in cases + extra]
    results["groove_refusals"] = sum(len(a.split()) == 2 for a in answers)
    results["grooves"] = len(answers) - results["groove_refusals"]
    results["drill_refusals"] = sum(row.endswith("\t-") for row in drills)
    results["fits_checks"] = sum(row.split("\t")[1] != "-" for row in fits)
    fit_input, fit_expected = [], []
    for row in fits:
        args_line, name, expected = row.split("\t", 2)
        fit_input.append(args_line + "\t" + name + "\n")
        fit_expected.append(expected)
    tests = [
        ("--series", "", series, False),
        ("--custom", custom, labels, False),
        ("--fits", "".join(fit_input), fit_expected, False),
        ("--drills", "".join(r.split("\t")[0] + "\n" for r in drills),
         [r.split("\t")[1] for r in drills], True),
        ("--grooves", "".join(r.rsplit("\t", 1)[0] + "\n" for r in cases + extra), answers, True)
    ]
    for mode, data, expected, numeric in tests:
        for binary in [args.native, *args.replay]:
            actual = run(binary, mode, data).splitlines()
            count = compare(mode, expected, actual, numeric)
            if mode == "--grooves":
                results["checked_sections"] = check_sections(cases + extra, actual)
        results[mode[2:] + "_rows"] = len(expected)
        if numeric:
            results[mode[2:] + "_binary64_fields"] = count
        results[mode[2:] + "_sha256"] = hashlib.sha256(
            (data + "\n".join(expected)).encode()).hexdigest()
    print(json.dumps(results, indent=2), flush=True)
    args.out.write_text(json.dumps(results, indent=2) + "\n")
    if args.timings:
        subset = "".join(fit_input[::13])
        answers = fit_expected[::13]
        ms = {"rows": len(answers), "runs": 3}
        ms["rust_ms"] = measure(args.rust, "--replay-fit", subset, answers)
        ms["native_ms"] = measure(args.native, "--fits", subset, answers)
        ms["ratio"] = round(ms["rust_ms"] / ms["native_ms"], 2)
        cold = "0 1 0 8\tM8\n"
        single = ["M8\t1"]
        ms["cold_rust_ms"] = measure(args.rust, "--replay-fit", cold, single)
        ms["cold_native_ms"] = measure(args.native, "--fits", cold, single)
        print(ms)
        args.timings.write_text(json.dumps(ms, indent=2) + "\n")


if __name__ == "__main__":
    main()
