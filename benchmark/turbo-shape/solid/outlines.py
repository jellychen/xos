"""Compare edge silhouettes by physical coverage, retaining both kernels' split counts."""

import argparse
import hashlib
import json
import math
from pathlib import Path
import random
import subprocess


def fixture(i, rng):
    kind = i % 3
    p = [rng.randint(-128, 128) / 8 for _ in range(3)]
    a, b, h = [rng.randint(16, 144) / 16 for _ in range(3)]
    if a == b:
        b += .25
    j = i // 3 % 16
    if j < 6:
        direction = [(-1 if j % 2 else 1) if d == j // 2 else 0 for d in range(3)]
    else:
        direction = [rng.uniform(-1., 1.) for _ in range(3)]
        if j == 6:
            direction[2] = 0.
    length = math.hypot(*direction)
    return [kind, *p, a, b, h, *(x / length for x in direction)]


def parse(line):
    count, *words = line.split()
    if int(count) <= 0 or len(words) != 10 * int(count):
        raise ValueError(f"empty, refused or malformed outline {line!r}")
    parts = []
    for j in range(0, len(words), 10):
        edge, whole, lo, hi, *coords = map(float, words[j:j+10])
        if not (0 <= lo < hi and all(map(math.isfinite, [hi, *coords]))):
            raise ValueError("invalid parameter range or endpoints")
        parts.append((edge, whole, lo, hi, tuple(coords[:3]), tuple(coords[3:])))
    if parts != sorted(parts):
        raise ValueError("unstable edge order")
    return parts


def coverage(case, parts):
    kind, x, y, z, a, b, h, *_ = case
    if kind == 0:
        if any(not whole or lo != 0 or hi != 1 for _, whole, lo, hi, *_ in parts):
            raise ValueError("box silhouette is not a set of full edges")
        return [v for p, q in sorted(sorted(s[-2:]) for s in parts) for v in (*p, *q)]
    runs = [[], []]
    for _, whole, _, _, p, q in parts:
        top = int(abs(p[2] - z - h) < 1.e-8)
        r = b if kind == 2 and top else a
        for u, v, w in (p, q):
            if abs(w - z - top*h) > 1.e-8 or abs(math.hypot(u-x, v-y)-r) > 1.e-8:
                raise ValueError("non-rim point or visible chart seam")
        angles = [math.atan2(v-y, u-x) % math.tau for u, v, _ in (p, q)]
        start, end = [0. if abs(t - math.tau) < 1.e-12 else t for t in angles]
        if whole and math.dist(p, q) < 1.e-10:
            runs[top].append((0., math.tau))
        elif start > end:
            runs[top].append((start, math.tau))
            if end > 0:
                runs[top].append((0., end))
        else:
            runs[top].append((start, end))
    result = []
    u, v, w = case[-3:]
    slope = 0. if kind == 1 else (b-a)/h
    scale = math.hypot(1., slope)
    for top, ring in enumerate(runs):
        merged = []
        for lo, hi in sorted(ring):
            if merged and lo < merged[-1] - 1.e-10:
                raise ValueError("overlapping outline spans")
            if merged and lo <= merged[-1] + 1.e-10:
                merged[-1] = hi
            else:
                merged.extend((lo, hi))
        # Test coverage against the exact cap and ruled-wall normals independently.
        cap = (w if top else -w) > 1.e-9
        for i in range(128):
            t = (i + .5) * math.tau / 128.
            wall = (u*math.cos(t) + v*math.sin(t) - slope*w) / scale > 1.e-9
            hit = any(lo <= t <= hi for lo, hi in ring)
            if hit != (wall != cap):
                raise ValueError(f"wrong visibility on rim {top} at angle {t}")
        result.extend((len(merged), *merged))
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("native", "rust", "out"):
        parser.add_argument("--" + name, type=Path, required=True)
    parser.add_argument("--replay", type=Path, action="append", default=[])
    parser.add_argument("--count", type=int, default=3072)
    args = parser.parse_args()
    rng = random.Random(31019)
    cases = [fixture(i, rng) for i in range(args.count)]
    data = "".join(" ".join(map(str, c)) + "\n" for c in cases).encode()
    native = subprocess.check_output([args.native], input=data)
    for program in args.replay:
        if subprocess.check_output([program], input=data) != native:
            raise ValueError(f"non-reproducible output from {program}")
    rust = subprocess.check_output([args.rust], input=data)
    counts = [0, 0]
    errors = [0., 0., 0.]
    bad = []
    for i, (case, x, y) in enumerate(zip(cases, native.splitlines(), rust.splitlines(), strict=True)):
        try:
            a, b = parse(x), parse(y)
            counts[0] += len(a)
            counts[1] += len(b)
            left, right = coverage(case, a), coverage(case, b)
            error = max(abs(u-v) for u, v in zip(left, right, strict=True))
            errors[case[0]] = max(errors[case[0]], error)
            if error > (0. if case[0] == 0 else 1.e-8):
                raise ValueError(f"coverage error {error}")
        except ValueError as exc:
            bad.append((i, str(exc)))
    if bad:
        raise ValueError((len(bad), bad[:12]))
    report = dict(count=args.count, replays=len(args.replay), native_parts=counts[0],
                  rust_parts=counts[1], max_error=errors,
                  rim_probes_per_kernel=sum(c[0] != 0 for c in cases) * 256,
                  inputs=hashlib.sha256(data).hexdigest(),
                  native=hashlib.sha256(native).hexdigest(), rust=hashlib.sha256(rust).hexdigest())
    result = json.dumps(report, sort_keys=True, indent=2)
    args.out.write_text(result + "\n")
    print(result)


if __name__ == "__main__":
    main()
