"""Compare independently built +Z cylinders with SolidCore and analytic principal moments."""

import argparse
import json
import math
import os
from pathlib import Path
import random
from statistics import median
import subprocess


SEED = 481275
LIMIT = 1.e-8
SIZES = {"rust": (2, 3, 3), "cpp": (4, 6, 4)}


def cases(count):
    """Row zero is a warmup. The final four rows must be rejected without a body."""
    randomizer = random.Random(SEED)
    rows = [(0., 0., 0., 1., 2.)]
    for _ in range(count):
        p = [randomizer.uniform(-10., 10.) for _ in range(3)]
        rows.append((*p, randomizer.uniform(.25, 3.), randomizer.uniform(.5, 8.)))
    for r, h in ((-1., 1.), (0., 1.), (1., -1.), (1., 0.)):
        rows.append((0., 0., 0., r, h))
    return rows


def expected(x, y, z, r, h):
    """Surface area, volume, centroid and centroidal tensor about the world axes."""
    if r <= 0. or h <= 0.:
        return None
    volume = math.pi * r * r * h
    radial = volume * (3. * r * r + h * h) / 12.
    return [2. * math.pi * r * (r + h), volume, x, y, z + h / 2.,
            radial, 0., 0., 0., radial, 0., 0., 0., volume * r * r / 2.]


def run(executable, name, payload, truth):
    """Check native incidence separately because the periodic seam conventions differ."""
    result = subprocess.run([executable, "--cylinder-trial"], input=payload, capture_output=True,
                            env={**os.environ, "RAYON_NUM_THREADS": "1"}, check=True, text=True)
    clock, elapsed = result.stderr.split()
    if clock != "cylinder_ns" or int(elapsed) <= 0:
        raise ValueError(("clock", name))
    lines = result.stdout.splitlines()
    if len(lines) != len(truth):
        raise ValueError(("count", name, len(lines)))
    measures = []
    for i, (line, target) in enumerate(zip(lines, truth)):
        fields = line.split()
        if fields[0] != str(i):
            raise ValueError(("index", name, i))
        if target is None:
            if fields[1:] != ["failed"]:
                raise ValueError(("accepted invalid size", name, i))
            continue
        if len(fields) != 18 or tuple(map(int, fields[1:4])) != SIZES[name]:
            raise ValueError(("incidence", name, i, fields[:4]))
        measures.append(list(map(float, fields[4:])))
    return int(elapsed) / (len(measures) - 1) / 1000., measures


def errors(a, b):
    """Enforce an absolute bound on every component before collapsing to maxima."""
    maxima = {}
    if len(a) != len(b):
        raise ValueError("missing measurements")
    for i, (actual, other) in enumerate(zip(a, b)):
        row = [abs(x - y) for x, y in zip(actual, other)]
        if len(row) != 14 or not all(math.isfinite(d) and d <= LIMIT for d in row):
            raise ValueError(("mass properties", i, actual, other))
        for key, delta in (("area_mm2", row[0]), ("volume_mm3", row[1]),
                           ("centroid_component_mm", max(row[2:5])), ("inertia_mm5", max(row[5:]))):
            maxima[key] = max(maxima.get(key, 0.), delta)
    return maxima


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("reference", type=Path)
    parser.add_argument("candidate", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--count", type=int, default=1024)
    parser.add_argument("--rounds", type=int, default=5)
    args = parser.parse_args()
    if not 1 <= args.count <= 100000 or not 1 <= args.rounds <= 50:
        parser.error("Invalid count or rounds")
    rows = cases(args.count)
    truth = [expected(*row) for row in rows]
    valid = [m for m in truth if m is not None]
    payload = "".join(" ".join(map(str, (i, *row))) + "\n" for i, row in enumerate(rows))
    programs = {"rust": args.reference, "cpp": args.candidate}
    times = {name: [] for name in programs}
    maxima = {}
    for turn in range(args.rounds):
        values = {}
        for name in (list(programs) if turn % 2 == 0 else reversed(programs)):
            us, values[name] = run(programs[name], name, payload, truth)
            times[name].append(us)
        current = {"rust_analytic": errors(values["rust"], valid),
                   "cpp_analytic": errors(values["cpp"], valid),
                   "rust_cpp": errors(values["rust"], values["cpp"])}
        for comparison, row in current.items():
            worst = maxima.setdefault(comparison, {})
            for key, delta in row.items():
                worst[key] = max(worst.get(key, 0.), delta)
    ratio = median(times["rust"]) / median(times["cpp"])
    report = dict(seed=SEED, count=args.count, warmup=1, invalid=4, absolute_limit=LIMIT,
                  vertices_edges_faces=SIZES, maxima=maxima, mean_us=times, ratio=ratio)
    args.output.write_text(json.dumps(report, indent=2, allow_nan=False) + "\n", encoding="utf8")
    print(report)


if __name__ == "__main__":
    main()
