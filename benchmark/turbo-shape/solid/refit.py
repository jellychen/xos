"""Compare polynomial control net fitting with SMLib and SolidCore separately."""

import argparse
import hashlib
import json
import math
from pathlib import Path
import random
import statistics
import struct
import subprocess


def knots(rng, count, degree, interval, nonuniform):
    start, end = interval
    spans = count - degree
    if nonuniform:
        cuts = sorted(rng.uniform(.04, .96) for _ in range(spans - 1))
    else:
        cuts = [i / spans for i in range(1, spans)]
    interior = [start + (end - start) * x for x in cuts]
    return [start] * (degree + 1) + interior + [end] * (degree + 1)


def fixture(rng, i):
    p, q, du, dv = [rng.randint(1, 5) for _ in range(4)]
    nu, nv = p + rng.randint(1, 5), q + rng.randint(1, 5)
    su, sv = rng.randint(1, 6), rng.randint(1, 6)
    kind = i % 16
    if kind == 0:
        du, su = 1, 1
    elif kind == 1:
        du, dv, su, sv = 1, 1, 1, 1
    elif kind == 2:
        p = q = du = dv = 3
        nu = nv = 4
        su = sv = 1
    elif kind == 3:
        du, dv, su, sv = 8, 6, 4, 3
    elif i % 128 == 4:
        du, dv, su, sv = 5, 4, 32, 26
    elif kind == 5:
        p = q = 1
        nu = nv = 2
    elif kind == 6:
        du, dv, su, sv = 1, 2, 5, 4
    elif kind == 7:
        p, q = 8, 7
        nu, nv = 10, 10
    u = knots(rng, nu, p, (-2., 3.) if i % 3 else (0., 1.), i % 2)
    v = knots(rng, nv, q, (11., 14.875) if i % 3 else (0., 1.), i % 2)
    points = [x for a in range(nu) for b in range(nv)
              for x in (float(a), float(b), rng.uniform(-2, 2))]
    return [nu, nv, p, q, du, dv, su, sv, *u, *v, *points]


def run(path, payload, count, timing=False):
    command = [path, "--time"] if timing else [path]
    rows = subprocess.run(command, input=payload, stdout=subprocess.PIPE,
                          check=True).stdout.splitlines()
    if len(rows) != count:
        raise ValueError(f"{path} returned {len(rows)} rows for {count} inputs")
    if timing:
        return sum(map(int, rows)) / count
    result = []
    for i, row in enumerate(rows):
        values = list(map(float, row.split()))
        if not all(map(math.isfinite, values)):
            raise ValueError(f"invalid number in row {i}")
        result.append(struct.pack(f"<{len(values)}d", *values))
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("native", "smlib", "rust", "out"):
        parser.add_argument("--" + name, type=Path, required=True)
    parser.add_argument("--replay", type=Path, action="append", default=[])
    parser.add_argument("--seed", type=int, default=15037)
    parser.add_argument("--count", type=int, default=4096)
    parser.add_argument("--repeat", type=int, default=3)
    args = parser.parse_args()
    if args.count < 1 or args.repeat < 0:
        parser.error("positive count and nonnegative repeats required")
    rng = random.Random(args.seed)
    cases = [fixture(rng, i) for i in range(args.count)]
    data = "".join(" ".join(map(str, c)) + "\n" for c in cases).encode()
    local = run(args.native, data, args.count)
    native = run(args.smlib, data, args.count)
    rust = run(args.rust, data, args.count)
    poles = two = same = bounds = 0
    errors = []
    for i, (case, a, b, c) in enumerate(zip(cases, local, native, rust)):
        du, dv, su, sv = case[4:8]
        count = (du + su) * (dv + sv)
        fields = 2 * (du + dv) + su + sv + 2 + 3 * count
        if len(a) != 8 * (fields + 1) or len(c) != len(a) or a[:-8] != b:
            errors.append(("smlib", i))
        poles += count
        special = min(du + su, dv + sv) == 2
        two += special
        same += a[:-8] == c[:-8]
        bounds += a[-8:] == c[-8:]
        if special and (a[:-8] == c[:-8] or a[-8:] == c[-8:]):
            errors.append(("unexpected two-pole equality", i))
        if not special and a != c:
            errors.append(("solidcore", i))
    for path in args.replay:
        if run(path, data, args.count) != local:
            errors.append(("replay", str(path)))
    if errors:
        raise ValueError((len(errors), errors[:12]))
    ns = {}
    if args.repeat:
        for name in ("native", "smlib", "rust"):
            ns[name] = round(statistics.median(
                run(getattr(args, name), data, args.count, True)
                for _ in range(args.repeat)), 1)
    report = dict(seed=args.seed, count=args.count, two_pole=two, poles=poles,
                  input_sha256=hashlib.sha256(data).hexdigest(),
                  output_sha256=hashlib.sha256(b"".join(local)).hexdigest(),
                  smlib_equal=args.count, rust_equal=same, rust_bounds_equal=bounds,
                  replays=len(args.replay), repeat=args.repeat, fit_ns=ns)
    content = json.dumps(report, indent=2, sort_keys=True)
    print(content)
    args.out.write_text(content + "\n")


if __name__ == "__main__":
    main()
