"""Reproduce the signed extrusion comparison on independent SolidCore and C++ builds."""

import argparse
import collections
import json
import math
from pathlib import Path
import random
import subprocess
import tempfile


NAMES = ("box", "bracket", "one-bore", "two-bores", "concave", "star-bore", "four-bores", "skew")
FIELDS = ("area", "volume", "x", "y", "z")


def rectangle(x, y, w, h):
    """Clockwise hole with the requested dimensions."""
    return [(x, y), (x, y + h), (x + w, y + h), (x + w, y)]


def profile(case, rng):
    """Produce nonintersecting profiles with analytically bounded separations."""
    w = 24 + rng.randrange(128) / 8
    h = 24 + rng.randrange(128) / 8
    outer = rectangle(0, 0, w, h)[::-1]
    kind = case % len(NAMES)
    holes = []
    if kind == 1:
        outer = [(0, 0), (w, 0), (w, 6), (7, 6), (7, h), (0, h)]
    if kind in (2, 3, 6):
        for i in range({2: 1, 3: 2, 6: 4}[kind]):
            x = 2 + (i % 2) * w / 2
            y = 2 + (i // 2) * h / 2
            holes.append(rectangle(x, y, 3 + rng.random() * 5, 3 + rng.random() * 5))
    if kind in (4, 5):
        n = 2 * rng.randrange(4, 13)
        outer = []
        for i in range(n):
            r = (15 if i % 2 else 8) + rng.random() * 2
            a = math.tau * i / n
            outer.append((r * math.cos(a), r * math.sin(a)))
        if kind == 5:
            holes = [rectangle(-2, -2, 4, 4)]
    if kind == 7:
        outer = [(-3, 0), (w, 2), (w + 7, h * .7), (w * .25, h + 1), (-8, 10)]
    return [outer, *holes]


def generate(stream, count):
    """Give both executables round-trippable decimals with varying origins and unit frames."""
    rng = random.Random(20261219)
    for i in range(count):
        height = (.75 + (i + 1) / 512) * (-1 if (i // len(NAMES)) % 2 else 1)
        origin = [rng.randrange(-8192, 8192) / 16 for _ in range(3)]
        a = (i // 16 % 4) * .27
        b = (i // 64 % 4) * .31
        x = (math.cos(a), math.sin(a), 0)
        y = (-math.sin(a) * math.cos(b), math.cos(a) * math.cos(b), math.sin(b))
        rings = profile(i, rng)
        row = [i, height, *origin, *x, *y, len(rings) - 1]
        for ring in rings:
            row.append(len(ring))
            for p in ring:
                row.extend(p)
        print(*row, file=stream)


def run(program, inputs, output):
    with inputs.open("rb") as source, output.open("wb") as results:
        subprocess.run([program], stdin=source, stdout=results, check=True)


def compare(source, candidate, count):
    """Fail explicitly for unclassified or unmatched cases and retain the first discrepancy."""
    groups = collections.defaultdict(collections.Counter)
    worst = {k: 0. for k in FIELDS}
    first = {}
    with source.open() as a, candidate.open() as b:
        for i in range(count):
            left, right = a.readline().split(), b.readline().split()
            if not left or not right or left[0] != str(i) or right[0] != str(i):
                raise ValueError(f"Incomplete results at {i}")
            group = groups[NAMES[i % len(NAMES)]]
            group["cases"] += 1
            if len(right) != 9:
                key = "candidate_error"
            elif len(left) != 9:
                key = "reference_error"
            elif left[1:4] != right[1:4]:
                key = "topology_difference"
            else:
                key = "pass"
                for field, x, y in zip(FIELDS, left[4:], right[4:]):
                    x, y = float(x), float(y)
                    error = abs(x - y)
                    if not math.isfinite(error):
                        raise ValueError(f"Non-finite result at {i}")
                    worst[field] = max(worst[field], error)
                    if error > 1e-8 + 1e-10 * max(abs(x), abs(y)):
                        key = "measure_difference"
            if key != "pass":
                first.setdefault(key, [i, left, right])
            group[key] += 1
        if a.read() or b.read():
            raise ValueError("Extra results")
    return {"count": count, "groups": groups, "max_absolute_error": worst, "first_failure": first}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("reference", type=Path)
    parser.add_argument("candidate", type=Path)
    parser.add_argument("report", type=Path)
    parser.add_argument("--count", type=int, default=100000)
    args = parser.parse_args()
    if args.count < 1 or args.count > 100000:
        raise ValueError("Count must be between one and 100000")
    with tempfile.TemporaryDirectory() as tmp:
        files = [Path(tmp) / name for name in ("input", "rust", "cpp")]
        with files[0].open("w") as stream:
            generate(stream, args.count)
        run(args.reference, files[0], files[1])
        run(args.candidate, files[0], files[2])
        report = compare(files[1], files[2], args.count)
    args.report.write_text(json.dumps(report, indent=2) + "\n")
    if report["first_failure"]:
        raise RuntimeError(report["first_failure"])
    print(args.count, "closed solids match", report["max_absolute_error"])


if __name__ == "__main__":
    main()
