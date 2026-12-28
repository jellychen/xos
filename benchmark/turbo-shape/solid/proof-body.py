"""Replay run-on columns against the fixed SolidCraft primitive records."""

import argparse
from collections import Counter
import hashlib
import math
from pathlib import Path
import random
import struct
import subprocess


def record(token, values):
    return token + " " + " ".join(str(struct.unpack("<Q", struct.pack("<d", x))[0]) for x in values)


def column(origin, normal=(0, 0, 1), radius=0.5, top=4., limit=2e-5, margin=1e-5):
    length = math.hypot(*normal)
    endpoint = [o + top*n/length for o, n in zip(origin, normal)]
    lo = [min(o, q)-radius for o, q in zip(origin, endpoint)]
    hi = [max(o, q)+radius for o, q in zip(origin, endpoint)]
    return [*origin, *normal, radius, top, *lo, *hi, limit, margin]


def columns(kind, center, size, rng, count):
    x, y, z = center
    radius, _, height = size
    end = z + (radius if kind == "S" else height)
    mid = [x, y, z]
    if kind == "B":
        mid = [x+radius/2, y+size[1]/2, z]
    for q in (column(mid), column([mid[0], mid[1], end])):
        yield "base", q
        for index in range(16):
            for bad in (math.inf, -math.inf, math.nan):
                edited = list(q)
                edited[index] = bad
                yield "invalid", edited
        for index in (6, 7, 14, 15):
            edited = list(q)
            edited[index] = -0.5
            yield "invalid", edited
        for index in (6, 7, 15):
            edited = list(q)
            edited[index] = 0.
            yield "invalid", edited
        for axis in range(3):
            edited = list(q)
            edited[8+axis] = edited[11+axis] + 1
            yield "invalid", edited
        for value in (0., 1e-12, 1e-21, 1e308):
            edited = list(q)
            edited[5] = value
            yield "invalid", edited
    for base_z in (z, end, end-1e-5, end+1e-5, end-1., end+1.):
        for delta in (0., 1e-5, math.nextafter(2e-5, 0.), 2e-5,
                      math.nextafter(2e-5, 1.), 4e-5, 1.):
            yield "plane", column([*mid[:2], base_z], limit=delta)
        for tilt in (0., 1e-12, 1e-9, math.nextafter(1e-9, 1.), 1e-6, .1, 1.):
            yield "tilt", column([*mid[:2], base_z], normal=(tilt, 0, 1.))
    for direction in ((1, 0, 0), (0, -2, 0), (0, 0, 5), (0, 0, -1), (.5, -2, 1)):
        for distance in (0., radius, radius+0.5, radius+0.50003, radius+0.50005, radius+1.):
            for z0 in (z, end, z+height/2):
                yield "axis", column([x+distance, y, z0], direction)
    for _ in range(count):
        p = [o+rng.uniform(-2, 2)*d for o, d in zip(center, size)]
        n = [rng.uniform(-1., 1.) for _ in range(3)]
        q = column(p, n, rng.uniform(.01, 2.)*radius, rng.uniform(.01, 2.)*height,
                   rng.uniform(0., .5)*height, 10**rng.uniform(-9, -2))
        yield "oblique", q
        q = column(p, (0., 0., rng.choice((-2., 4.))), q[6], q[7], q[14], q[15])
        yield "parallel", q


def special_columns(center):
    yield "invalid", [0.] * 16
    yield "invalid", [*([0.] * 5), 1., *([0.] * 10)]
    seed = column(center)
    for index in (6, 7, 15):
        q = list(seed)
        q[index] = -0.
        yield "invalid", q
    for signs in ((1., 1., 1.), (1., -1., -1.)):
        q = list(seed)
        q[3:6] = [sign * 1.e308 for sign in signs]
        yield "invalid", q
    q = list(seed)
    q[8:14] = [math.inf] * 3 + [-math.inf] * 3
    yield "invalid", q
    q = list(seed)
    q[8:14] = [*center, *center]
    yield "singleton", q
    for index in (3, 5, 6, 7, 14, 15):
        for value in (math.nextafter(0., 1.), math.nextafter(1.e-12, 1.),
                      math.nextafter(math.inf, 0.)):
            q = list(seed)
            q[index] = value
            yield "finite", q


def workload(count, extended=False):
    inputs, labels = [], []
    rng = random.Random(0x2E34587E)
    for kind in ("TEUW" if extended else "BCFS"):
        for i in range(8):
            scale = (1., .125, 128., 2048.)[i % 4]
            origin = [0.]*3 if i == 0 else [rng.randint(-10, 10)*scale for _ in range(3)]
            size = [scale*x for x in (2., 3., 4.)]
            inputs.append(record(kind, origin+size))
            if extended:
                for category, values in special_columns(origin):
                    inputs.append(record("Q", values))
                    labels.append((kind, category, len(inputs)))
            for category, values in columns(kind, origin, size, rng, count):
                inputs.append(record("Q", values))
                labels.append((kind, category, len(inputs)))
    return ("\n".join(inputs)+"\n").encode(), labels


def run(args):
    if args.extended and not args.exporter:
        raise ValueError("the additional support cases require --exporter")
    for executable in filter(None, [args.native, args.exporter, *args.local]):
        if subprocess.check_output([executable], input=b""):
            raise ValueError("unexpected result from an empty batch")
    data, labels = workload(args.count, args.extended)
    if args.write:
        args.write.write_bytes(data)
    print("input", len(labels), hashlib.sha256(data).hexdigest())
    native_data = data
    if args.exporter:
        primitives = b"".join(line for line in data.splitlines(keepends=True) if not line.startswith(b"Q "))
        records = subprocess.check_output([args.exporter, "--records"], input=primitives)
        wire = records.splitlines(keepends=True)
        if len(wire) != len(primitives.splitlines()) or not all(line.startswith(b"R ") for line in wire):
            raise ValueError("wrong number of shared records")
        stream = iter(wire)
        native_data = b"".join(line if line.startswith(b"Q ") else next(stream)
                              for line in data.splitlines(keepends=True))
        print("shared records", len(wire), hashlib.sha256(native_data).hexdigest())
    if args.native:
        reference = subprocess.check_output([args.native], input=native_data)
        args.results.write_bytes(reference)
    else:
        reference = args.results.read_bytes()
    expected = reference.splitlines()
    if len(expected) != len(labels) or any(y not in (b"0", b"1") for y in expected):
        raise ValueError("invalid reference output")
    print("native", hashlib.sha256(reference).hexdigest())
    rejected = sum(category == "invalid" for _, category, _ in labels)
    print("invalid cases", rejected)
    errors = 0
    for executable in args.local:
        local = subprocess.check_output([executable], input=data)
        observed = local.splitlines()
        if len(observed) != len(expected):
            raise ValueError("wrong number of answers")
        counts = Counter()
        bad = []
        for label, x, y in zip(labels, expected, observed):
            kind, category, line = label
            if category == "invalid" and (x != b"0" or y != b"0"):
                raise AssertionError(f"invalid column accepted at {line}")
            counts[kind, int(x), "same" if x == y else "different"] += 1
            if x != y:
                bad.append((kind, category, line, x, y))
        print(executable, hashlib.sha256(local).hexdigest(), "different", len(bad))
        print(sorted(counts.items()))
        if bad:
            print(bad[:10])
            errors += len(bad)
    if errors:
        raise SystemExit(1)


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("--results", type=Path, required=True)
    cli.add_argument("--native", type=Path)
    cli.add_argument("--exporter", type=Path, help="compare both methods on the same support records")
    cli.add_argument("--extended", action="store_true", help="additional shared bodies and limits")
    cli.add_argument("--write", type=Path)
    cli.add_argument("--count", type=int, default=1536)
    cli.add_argument("--local", action="append", type=Path, default=[])
    run(cli.parse_args())
