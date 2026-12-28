"""Replay certified contact and depth queries against native SolidCore."""

import argparse
from concurrent.futures import ThreadPoolExecutor
import itertools
import math
from pathlib import Path
import random
import struct
import subprocess


def shape(kind, xyz, size):
    return " ".join(map(str, (kind, *xyz, *size)))


def box(x=0, y=0, z=0, size=(1, 1, 1)):
    return shape("B", (x, y, z), size)


def ball(x=0, y=0, z=0, radius=1):
    return shape("S", (x, y, z), (radius,) * 3)


def row(op, a, b, tol=1e-6, budget=100000):
    bits = struct.unpack("<Q", struct.pack("<d", tol))[0]
    return f"{op} {bits} {budget} {a} {b}"


def cases():
    unit = box()
    sphere = ball()
    for tol in (0, -1, math.inf, math.nan):
        for shape_a in (sphere, unit):
            yield row("M", shape_a, shape_a, tol)
            for budget in (0, 1, 2, 100000):
                yield row("P", shape_a, shape_a, tol, budget)
    for budget in (*range(10), 2**64 - 1):
        yield row("P", sphere, ball(1), budget=budget)
    for offset in (0, 0.25, 1, 1.5, 2, 2.25, 4):
        for radius in (0.5, 1, 1.5, 2):
            yield row("P", sphere, ball(offset, radius=radius))
        for op in ("M", "I"):
            yield row(op, sphere, ball(offset))
    for delta in itertools.product((0, 1, 1.2, 0.25), repeat=3):
        other = box(*delta)
        for op in ("M", "I"):
            yield row(op, unit, other)
        if max(delta) >= 1:
            yield row("P", unit, other)
    for i in range(3):
        xyz = [0, 0, 0]
        for x in (1-5e-6, 1-1e-7, 1+1e-7, 1+5e-6):
            xyz[i] = x
            for op in ("I", "M"):
                yield row(op, unit, box(*xyz))
            yield row("P", unit, box(*xyz), 1e-5)
        xyz[i] = 2
        for fuel in (0, 17, 605, 617, 618, 630, 631, 643, 644):
            yield row("P", unit, box(*xyz), budget=fuel)
    for a, b in ((box(size=(4, 4, 4)), box(1, 1, 1)),
                 (box(-3, -1, -1, (6, 2, 2)), box(-1, -3, -1, (2, 6, 2))),
                 (sphere, box(8)), (ball(1, 2, 3), ball(8, 8, 8))):
        for op in ("I", "M"):
            yield row(op, a, b)
            yield row(op, b, a)
    rng = random.Random(0x2E34587E)
    for i in range(192):
        scale = (0.25, 1, 64, 1024)[i % 4]
        point = [rng.randint(-12, 12)*scale for _ in range(3)]
        shift = (0, 1024, -1024, 1e6)[(i//4) % 4]
        a = ball(*(x+shift for x in point), rng.uniform(0.5, 6)*scale)
        b = ball(*(x+shift+rng.uniform(-6, 6)*scale for x in point), rng.uniform(0.5, 6)*scale)
        yield row("P", a, b)
        size = [rng.randint(1, 20)*scale for _ in range(3)]
        c = box(*point, size)
        translate = [rng.randint(-10, 10)*scale for _ in range(3)]
        d = box(*(p+t for p, t in zip(point, translate)), size)
        for op in ("M","I"):
            yield row(op, c, d)
        if i < 48:
            point[i%3] += size[i%3]
            yield row("P", c, box(*point,size))
    yield row("M", unit, box(2), 1.)


def crowded():
    """Densely overlapping spheres and nearly flush block corners."""
    rng = random.Random(0x2E34587E)
    for _ in range(128):
        a = [rng.uniform(-8, 8) for _ in range(3)]
        b = [p + rng.uniform(-3, 3) for p in a]
        x, y = rng.uniform(.75, 4), rng.uniform(.75, 4)
        for op in ("M", "I"):
            yield row(op, ball(*a, x), ball(*b, y))
    for i in range(128):
        a = [rng.uniform(.5, 10) for _ in range(3)]
        b = list(a)
        b[i % 3] += 1e-6 * (i % 10 - 5)
        yield row("P", box(size=a), box(*b, a), 1e-5)


def shifted():
    """Repeat one family with all three slab orderings and translated charts."""
    for axis, x, y in itertools.product(range(3), range(3, 10), range(1, 7)):
        a = [x, x * 3, x * 3]
        size = [x, y, x]
        b = list(a)
        b[axis] += size[axis]
        yield row("P", box(*a, size), box(*b, size))


def replay(executable, inputs):
    result = subprocess.run([str(executable)], text=True, input="\n".join(inputs)+"\n",
                            stdout=subprocess.PIPE, check=True)
    rows = result.stdout.splitlines()
    if len(rows) != len(inputs):
        raise ValueError((len(inputs), len(rows)))
    return rows


def replay_limit(native, translations):
    """Replay the same translated block with and without preceding queries."""
    target = translations[42].replace(" 100000 ", " 740 ")
    single = replay(native, [target])[0]
    after = replay(native, translations[:42] + [target])[-1]
    print("native poll threshold", single, "after 42 queries", after)
    if single.split()[0] != "bracket" or after.split()[0] != "work-limit":
        raise AssertionError("native budget behavior changed at the threshold")


def compare(args):
    base = list(dict.fromkeys(cases()))
    additional = list(crowded())
    translations = list(shifted())
    inputs = base + additional + translations
    if args.write:
        args.write.write_text("\n".join(inputs)+"\n")
    if args.native:
        # Keep translated bodies isolated so each query starts with an empty
        # native memo table. Check the same cases in one process separately.
        chunks = [base[i:i+16] for i in range(0, len(base),16)]
        chunks.extend(additional[i:i+64] for i in range(0, len(additional),64))
        chunks.extend([line] for line in translations)
        batch = replay(args.native, translations)
        replay_limit(args.native, translations)
        if args.batch:
            args.batch.write_text("\n".join(batch)+"\n")
        with ThreadPoolExecutor(max_workers=args.jobs) as pool:
            outputs = pool.map(lambda batch: replay(args.native, batch),chunks)
            native = list(itertools.chain.from_iterable(outputs))
        if args.results:
            args.results.write_text("\n".join(native)+"\n")
    else:
        native = args.results.read_text().splitlines()
        batch = args.batch.read_text().splitlines() if args.batch else []
    if len(native) != len(inputs):
        raise ValueError("reference size mismatch")
    if batch:
        if len(batch) != len(translations):
            raise ValueError("wrong replay count")
        cold = native[-len(translations):]
        differences = [(a.split(), b.split()) for a, b in zip(cold, batch) if a != b]
        print("native repeated-run budget discrepancies", len(differences), "of", len(batch))
        if len(differences) != 84:
            raise AssertionError("review the native repeated-run baseline")
        if any(a[0] != b[0] or a[2:] != b[2:] for a, b in differences):
            raise AssertionError("native repeat changed a result beyond the budget")
    if args.local:
        local = replay(args.local, inputs)
        limited = translations[42].replace(" 100000 ", " 740 ")
        if replay(args.local, translations[:42] + [limited])[-1].split()[0] != "bracket":
            raise AssertionError("local budget depends on prior queries")
        errors = []
        for op in "MIP":
            rows = [(i, a, b) for i, a, b in zip(inputs, native, local) if i.startswith(op)]
            bad = [(i, a, b) for i, a, b in rows if a != b]
            errors.extend(bad)
            print(op, len(rows), "mismatched", len(bad))
            for line in bad[:4]:
                print(*line, sep="\n")
        if errors:
            raise SystemExit(1)


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("--native", type=Path)
    cli.add_argument("--batch", type=Path)
    cli.add_argument("--results", type=Path)
    cli.add_argument("--write", type=Path)
    cli.add_argument("--local", type=Path)
    cli.add_argument("--jobs", type=int, default=3)
    compare(cli.parse_args())
