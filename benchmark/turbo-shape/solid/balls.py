"""Compare native one-face sphere records and benchmark construction separately."""

import argparse
from collections import Counter
from hashlib import sha256
import json
import math
from pathlib import Path
import random
from statistics import median
import subprocess


def make(rng, index):
    kind = index % 10
    radius = 10.0 ** rng.uniform(-2., 2.)
    center = [radius * rng.uniform(-60., 60.) for _ in range(3)]
    if kind == 0:
        center = [0.] * 3
    shift = [0.] * 3 if kind <= 1 else [radius * rng.uniform(-10., 10.) for _ in range(3)]
    scale = 1. if kind in (0, 1, 2, 4, 6) else rng.uniform(.5, 2.)
    sx, sy, sz = [scale] * 3
    if kind >= 8:
        sy, sz = rng.uniform(.5, 2.), rng.uniform(.5, 2.)
    if kind <= 3 or kind == 8:
        axes = [sx, 0., 0., 0., sy, 0., 0., 0., sz]
    else:
        a, b, c = [rng.uniform(-math.pi, math.pi) for _ in range(3)]
        if kind in (4, 5):
            b = c = 0.
        x, y = math.cos(a), math.sin(a)
        u, v = math.cos(b), math.sin(b)
        p, q = math.cos(c), math.sin(c)
        axes = [sx*x*u, sx*y*u, -sx*v,
                sy*(x*v*q-y*p), sy*(y*v*q+x*p), sy*u*q,
                sz*(x*v*p+y*q), sz*(y*v*p-x*q), sz*u*p]
    return [*center, radius, *axes, *shift]


def encode(rows):
    return "".join(" ".join(map(repr, row)) + "\n" for row in rows).encode()


def replay(path, data, mode):
    command = [path, mode] if mode else [path]
    return subprocess.check_output(command, input=data, timeout=240).splitlines()


def timings(programs, seed, rounds):
    report = {}
    for kind, subset in (("sphere", range(8)), ("ellipsoid", range(8, 10))):
        rng = random.Random(seed)
        data = encode([make(rng, i) for i in range(640) if i % 10 in subset])
        # Compare exactly the timed rows outside the timer, including all controls.
        native = replay(programs["native"], data, "--mesh")
        if len(native) != data.count(b"\n"):
            raise ValueError((kind, "incomplete timing corpus"))
        for key in ("smlib", "rust"):
            other = replay(programs[key], data, "")
            end = 242 if key == "smlib" else 241
            for index, (a, b) in enumerate(zip(native, other, strict=True)):
                fields = [float(x).hex() for x in a.split()]
                expected = [float(x).hex() for x in b.split()]
                if len(fields) != 242 or len(expected) != 242 or fields[:end] != expected[:end]:
                    raise ValueError((kind, key, index, "timed record mismatch"))
        times = {key: [] for key in programs}
        names = list(programs)
        for turn in range(rounds + 1):
            for key in names[turn % 3:] + names[:turn % 3]:
                results = [tuple(map(int, row.split())) for row in replay(programs[key], data, "--time")]
                if len(results) != data.count(b"\n") or any(valid != 1 or elapsed <= 0 for elapsed, valid in results):
                    raise ValueError((kind, key, "timing output"))
                if turn:
                    times[key].append(sum(elapsed for elapsed, _ in results))
        medians = {key: median(values) for key, values in times.items()}
        report[kind] = dict(input_sha256=sha256(data).hexdigest(), count=data.count(b"\n"),
                            verified_records=len(native), times_ns=times, median_ns=medians,
                            ratio={key: medians[key] / medians["native"] for key in ("smlib", "rust")})
    return report


def test(args, programs):
    groups = {"topology": (0, 7), "poles": (7, 13), "knots": (13, 33),
              "surface": (33, 213), "edge": (213, 241), "tolerance": (241, 242)}
    same = {key: Counter({field: 0 for field in groups}) for key in ("smlib", "rust")}
    maximum = {key: Counter() for key in same}
    first = {}
    inputs, outputs = sha256(), sha256()
    rng = random.Random(args.seed)
    shapes = Counter()
    for start in range(0, args.count, 256):
        rows = [make(rng, i) for i in range(start, min(start+256, args.count))]
        data = encode(rows)
        inputs.update(data)
        mode = "--mesh" if args.mesh else ""
        native = replay(programs["native"], data, mode)
        for path in args.repeat:
            if replay(path, data, mode) != native:
                raise ValueError((start, path, "different replay"))
        outputs.update(b"\n".join(native) + b"\n")
        for key in same:
            other = replay(programs[key], data, "")
            for index, (row, line, reference) in enumerate(zip(rows, native, other, strict=True), start):
                source = list(map(float, line.split()))
                target = list(map(float, reference.split()))
                if len(source) != 242 or len(target) != 242 or not all(map(math.isfinite, source + target)):
                    raise ValueError((index, key, len(source), len(target), row))
                if key == "smlib":
                    if source[6] != (index % 10 < 8):
                        raise ValueError((index, "wrong analytic label"))
                    shapes["sphere" if source[6] else "ellipsoid"] += 1
                for field, (lo, hi) in groups.items():
                    a, b = source[lo:hi], target[lo:hi]
                    if a == b and all(x or x.hex() == y.hex() for x, y in zip(a, b)):
                        same[key][field] += 1
                    else:
                        maximum[key][field] = max(maximum[key][field], max(abs(x-y) for x,y in zip(a,b)))
                        at = next(i for i in range(lo, hi) if source[i].hex() != target[i].hex())
                        first.setdefault(key+"_"+field, [index, at, source[at], target[at]])
        print(start + len(rows), flush=True)
    report = dict(seed=args.seed, count=args.count, kinds=shapes, mesh_cases=args.count if args.mesh else 0,
                  positions=81*args.count, seam_checks=18*args.count, identical_replays=len(args.repeat),
                  input_sha256=inputs.hexdigest(), native_sha256=outputs.hexdigest(), bit_equal=same,
                  max_absolute=maximum, first_difference=first)
    failures = [key for key in first if key != "rust_tolerance"]
    return report, failures


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("native", "rust", "smlib", "out"):
        parser.add_argument("--"+key, type=Path, required=True)
    parser.add_argument("--repeat", type=Path, action="append", default=[])
    parser.add_argument("--count", type=int, default=4096)
    parser.add_argument("--seed", type=int, default=731409)
    parser.add_argument("--rounds", type=int, default=0)
    parser.add_argument("--mesh", action="store_true")
    args = parser.parse_args()
    if args.count < 10 or args.rounds < 0:
        parser.error("at least ten cases and nonnegative rounds required")
    programs = {k: getattr(args, k) for k in ("native", "rust", "smlib")}
    if args.rounds:
        report = dict(seed=args.seed, rounds=args.rounds, groups=timings(programs, args.seed, args.rounds))
        failures = []
    else:
        report, failures = test(args, programs)
    args.out.write_text(json.dumps(report, indent=2, sort_keys=True)+"\n")
    print(report)
    if failures:
        raise SystemExit(1)


if __name__ == "__main__":
    main()
