"""Cross-check capped meridian sweeps with Rust and independent polynomial integrals."""

import argparse
from collections import Counter
import json
import math
import os
from pathlib import Path
import random
from statistics import median
import subprocess


SEED = 530712
LIMIT = 1.e-8
SHAPES = {
    "rod": [(0, 0), (3, 0), (3, 4), (0, 4)],
    "tube": [(1, 0), (3, 0), (3, 4), (1, 4)],
    "cone": [(0, 0), (3, 0), (0, 4)],
    "shoulder": [(0, 0), (4, 0), (4, 1), (3, 1), (3, 3), (2, 4), (0, 4)],
    "bore": [(1, 0), (4, 0), (4, 1), (3, 1), (3, 3), (2, 4), (1, 4)],
    "groove": [(1, 0), (4, 0), (4, 1), (3, 1), (3, 3), (4, 3), (4, 4), (1, 4)],
    "tips": [(0, 0), (2, 1), (2, 3), (0, 4)],
    "cup": [(0, 0), (4, 0), (4, 5), (2, 5), (2, 2), (0, 2)],
    "diamond": [(1, 2), (2, 0), (4, 2), (2, 4)],
    "taper": [(1, 0), (3, 0), (4, 4), (2, 4)],
}


def cases(count):
    """Vary section dimensions, heights and angles, retaining exact quadrant cases."""
    rng = random.Random(SEED)
    for i in range(count):
        for name, polygon in SHAPES.items():
            deg = (360, 15, 90, 120, 180, 210, 270, 330)[i % 8]
            if i >= 8 and i % 4:
                deg = rng.uniform(12., 348.)
            sx, sy, shift = 1., 1., 0.
            if i >= 8:
                sx, sy = rng.uniform(.55, 2.), rng.uniform(.55, 2.)
                shift = rng.uniform(-4., 4.)
            yield name, math.radians(deg), [(sx * x, sy * y + shift) for x, y in polygon]


def exact(theta, points):
    """Integrate signed triangles with a cubic-exact four-point rule, then integrate azimuth."""
    area = section = 0.
    r = rr = rz = rrr = rrz = rzz = 0.
    for (a, b), (c, d) in zip(points, points[1:] + points[:1]):
        area += theta * (a + c) * math.hypot(a - c, b - d) / 2.
        signed = (a * d - b * c) / 2.
        section += signed
        for u, v, w in ((1/3, 1/3, -27), (.2, .2, 25), (.2, .6, 25), (.6, .2, 25)):
            x, z = u * a + v * c, u * b + v * d
            mass = signed * w * x / 48.
            r += mass
            rr += mass * x
            rz += mass * z
            rrr += mass * x * x
            rrz += mass * x * z
            rzz += mass * z * z
    if theta < math.tau:
        area += 2. * section
    vol = theta * r
    co, si = math.sin(theta), 2. * math.sin(.5 * theta) ** 2
    xx = rrr * (.5 * theta + .25 * math.sin(2. * theta))
    yy, zz = theta * rrr - xx, theta * rzz
    x, y, z = rr * co / vol, rr * si / vol, rz / r
    xy = vol * x * y - .5 * rrr * co * co
    xz, yz = vol * x * z - rrz * co, vol * y * z - rrz * si
    xx -= vol * x * x
    yy -= vol * y * y
    zz -= vol * z * z
    return [area, vol, x, y, z, yy + zz, xy, xz, xy, xx + zz, yz, xz, yz, xx + yy]


def batch(binary, rows):
    """Time only construction, native manifold query and mass properties after warmup."""
    payload = []
    for i, (name, angle, section) in enumerate([rows[0], *rows]):
        data = sum(section, ()) if section else (name,)
        payload.append(" ".join(map(str, [i, len(section), angle, *data])))
    result = subprocess.run([binary, "--revolve-trial"], input="\n".join(payload) + "\n", timeout=120,
                            text=True, capture_output=True, check=True,
                            env={**os.environ, "RAYON_NUM_THREADS": "1"})
    out = []
    for index, line in enumerate(result.stdout.splitlines()):
        fields = line.split()
        if int(fields[0]) != index or len(fields) not in (2, 18):
            raise ValueError(line)
        if index:
            out.append(fields[1] if len(fields) == 2 else list(map(float, fields[1:])))
    if len(out) != len(rows):
        raise ValueError("missing result")
    ns, = [int(line.split()[1]) for line in result.stderr.splitlines()
           if line.startswith("revolve_ns ")]
    return out, ns


def run(binary, rows):
    """Bound lifetime effects identically in both kernels, including an untimed first row."""
    results = []
    elapsed = 0
    for i in range(0, len(rows), 128):
        out, ns = batch(binary, rows[i:i + 128])
        results.extend(out)
        elapsed += ns
    return results, elapsed


def error(actual, target):
    """Mixed absolute and relative tolerance for zero products of inertia."""
    if not all(map(math.isfinite, actual)):
        raise ValueError("nonfinite property")
    return max(abs(a - t) / max(1., abs(t)) for a, t in zip(actual, target, strict=True))


def boundaries(rust, cpp):
    """Count reference refusals separately from physical errors, outside the timing run."""
    angles = [1e-6, 1e-5, 90.000001, 180.00001, 180.000001, 180.0001, 180.001,
              180.01, 359.99998, 359.999989]
    rows = [(name, math.radians(deg), p) for deg in angles for name, p in SHAPES.items()]
    reference, _ = run(rust, rows)
    actual, _ = run(cpp, rows)
    refused = Counter()
    pair = worst = 0.
    relative_volume = 0.
    for i, ((name, theta, section), a, b) in enumerate(zip(rows, reference, actual, strict=True)):
        if isinstance(b, str):
            raise ValueError((name, theta, b))
        target = exact(theta, section)
        worst = max(worst, error(b[3:], target))
        relative_volume = max(relative_volume, abs(b[4] / target[1] - 1.))
        if isinstance(a, str):
            refused[angles[i // len(SHAPES)]] += 1
            continue
        pair = max(pair, error(b[3:], a[3:]))
    if max(worst, pair, relative_volume) > LIMIT:
        raise ValueError(("boundaries", worst, pair, relative_volume))
    return dict(cases=len(rows), angles=angles, rust_refusals=refused,
                compared=len(rows) - sum(refused.values()), pair_error=pair,
                cpp_error=worst, relative_volume=relative_volume)


def curved(rust, cpp):
    """Check exact volumes and compare all fourteen properties on nonlinear profiles."""
    rates = {"ring": 4. * math.pi, "sphere": 16. / 3., "quadratic": 44. / 15.}
    angles = [15, 45, 90, 120, 180, 210, 270, 330, 360]
    rows = [(name, math.radians(deg), []) for name in rates for deg in angles]
    reference, _ = run(rust, rows)
    actual, _ = run(cpp, rows)
    pair = volume = different = 0
    for (name, theta, _), a, b in zip(rows, reference, actual, strict=True):
        if isinstance(a, str) or isinstance(b, str):
            raise ValueError((name, theta, a, b))
        pair = max(pair, error(b[3:], a[3:]))
        volume = max(volume, abs(a[4] - rates[name] * theta), abs(b[4] - rates[name] * theta))
        different += a[:3] != b[:3]
    if pair > LIMIT or volume > LIMIT:
        raise ValueError(("curved", pair, volume))
    return dict(cases=len(rows), angles=angles, profiles=list(rates), pair_error=pair,
                volume_absolute=volume, different_counts=different)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("rust")
    parser.add_argument("cpp")
    parser.add_argument("output", type=Path)
    parser.add_argument("--count", type=int, default=128)
    parser.add_argument("--runs", type=int, default=3)
    args = parser.parse_args()
    if args.count <= 0 or args.runs < 0:
        parser.error("count must be positive and runs nonnegative")
    rows = list(cases(args.count))
    valid = set(range(len(rows)))
    report = dict(seed=SEED, cases=len(rows), limit=LIMIT, batch_size=128, warmup_per_batch=1)
    outputs = {}
    for key, binary in (("cpp", args.cpp), ("rust", args.rust)):
        results, _ = run(binary, rows)
        outputs[key] = results
        stats = {name: Counter() for name in SHAPES}
        worst = 0.
        failures = []
        for i, ((name, theta, section), actual) in enumerate(zip(rows, results)):
            status = actual
            if isinstance(actual, list):
                diff = error(actual[3:], exact(theta, section))
                worst = max(diff, worst)
                status = "pass" if diff <= LIMIT else "mismatch"
            stats[name][status] += 1
            if status != "pass":
                valid.discard(i)
                failures.append(i)
        report[key] = dict(stats=stats, worst=worst, failures=failures)
    ids = sorted(valid)
    pairs = [(outputs["cpp"][i], outputs["rust"][i]) for i in ids]
    report["compared"] = len(ids)
    report["different_counts"] = sum(x[:3] != y[:3] for x, y in pairs)
    report["pair_error"] = max((error(x[3:], y[3:]) for x, y in pairs), default=None)
    if ids and args.runs:
        timing = {"cpp": [], "rust": []}
        samples = [rows[i] for i in ids]
        for rep in range(args.runs):
            for key in (("cpp", "rust") if rep % 2 else ("rust", "cpp")):
                current, elapsed = run(getattr(args, key), samples)
                if any(actual != outputs[key][i] for i, actual in zip(ids, current)):
                    raise ValueError(("unstable", key))
                timing[key].append(elapsed)
        report["ns"] = timing
        report["rust_over_cpp"] = median(timing["rust"]) / median(timing["cpp"])
    report["curved"] = curved(args.rust, args.cpp)
    report["boundaries"] = boundaries(args.rust, args.cpp)
    args.output.write_text(json.dumps(report, indent=2, allow_nan=False) + "\n")
    print(len(rows), len(ids), report["cpp"]["worst"], report.get("rust_over_cpp"))
    if len(ids) != len(rows) or report["pair_error"] > LIMIT:
        raise SystemExit("revolve comparison failed")


if __name__ == "__main__":
    main()
