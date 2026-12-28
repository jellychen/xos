#!/usr/bin/env python3
"""Compare native SolidCore hatching and one or more independent C++ builds, word by word."""

import argparse
from collections import Counter
from concurrent.futures import ThreadPoolExecutor
import hashlib
import itertools
import math
from pathlib import Path
import random
import statistics
import struct
import subprocess
import sys


def words(*fields):
    """Emit unsigned IEEE words including signed zero, infinities and quiet NaNs."""
    return " ".join(str(n) for n in struct.unpack(f"<{len(fields)}Q",
                    struct.pack(f"<{len(fields)}d", *fields)))


def family(angle=0., origin=(0., 0.), dx=0., dy=1., dashes=()):
    """Encode one validated or intentionally malformed family."""
    return f"{words(angle, *origin, dx, dy)} {len(dashes)} {words(*dashes)}"


def polygon(vertices):
    """Close the last side with exactly the same point as the first."""
    return ["L " + words(*a, *b) for a, b in zip(vertices, vertices[1:] + vertices[:1])]


def square(r, x=0., y=0., reverse=False):
    """Return either winding of an axis-aligned box."""
    points = [(x-r, y-r), (x+r, y-r), (x+r, y+r), (x-r, y+r)]
    return polygon(points[::-1] if reverse else points)


def circle(r, x=0., y=0., split=False):
    """Use a single turn or a pair of semicircles."""
    return ["A " + words(x, y, r, i*math.pi, math.pi if split else math.tau)
            for i in range(2 if split else 1)]


def clip(families, outer, *holes):
    """Serialize a borrowed region without converting its geometry."""
    def loop(sides):
        return f"{len(sides)} " + " ".join(sides)
    return f"H {len(families)} {' '.join(families)} {loop(outer)} {len(holes)} " + \
        " ".join(loop(h) for h in holes)


def controls():
    """Exercise each admission guard and expensive work cap only once per run."""
    box = square(3.)
    f = family()
    for x, y, width in [(0., 0., -0.), (-0., -0., 2.), (1.e308, 0., 1.e308),
                        (0., 0., math.ulp(0.)), (0., 0., 2*math.ulp(0.)),
                        (math.nan, 0., 2.), (0., 0., math.inf), (math.inf, 1., 2.)]:
        yield "pen-limit", "D " + words(x, y, width)
    for fs in [[], [f]*64, [f]*65, [family(dashes=(1.,)*7)], [family(math.inf)],
               [family(origin=(math.nan, 0.))], [family(dx=100001.)], [family(dy=0.)],
               [family(dashes=(math.inf,))], [family(dashes=(0., -0.))],
               [family(dy=math.ulp(0.))], [family(dy=2.**-50)], [family(dy=.0005)],
               [family(dashes=(1.e-7,))], [family(dashes=(.00012,), dy=10.)],
               [family(dy=.001), family(dy=.001)], [f, family(dashes=(0.,))],
               [family(dashes=(1., 2.**-126))], [family(dashes=(1., 2.**-127))]]:
        yield "limits", clip(fs, box)
    for loops in [([],), (box[:2],), (box, [], []), (box*2049,), (box, *([[]]*2731)),
                  (box, square(1.), square(.25)), (box, square(1., 2.)), (box, square(1., 4.)),
                  (circle(3.), circle(1.), circle(2.)), (circle(3.), circle(3.)),
                  (circle(3.), circle(1., math.ulp(0.))), (circle(-1.),), (circle(math.inf),),
                  (circle(3., 99999.),), (circle(3.), box), (box, circle(1.)),
                  (["A " + words(0., 0., 3., 0., math.pi)],),
                  ([box[0], *box[2:], box[1]],), (["C " + words(*range(8))] + box[1:],),
                  (["Q " + words(*range(7))] + box[1:],)]:
        yield "boundaries", clip([f], *loops)
    many = polygon([(i, i*i/1000.) for i in range(2200)])
    yield "work", clip([f], many)
    holes = [square(.24, x, y) for x in (-2., -1., 0., 1., 2.) for y in range(-2, 3)]
    yield "dense", clip([family(dy=.0007)], box, *holes)
    slots = [polygon([(x, -2.9), (x+1., -2.9), (x+1., 2.9), (x, 2.9)]) for x in (-2., 0., 1.5)]
    yield "events", clip([family(dy=.00065)], box, *slots)
    yield "marks", clip([family(dy=16., dashes=(0., 0., 0., 0., 0., 1./1024))], square(4.))
    yield "exact-index", clip([family(dy=2.**-51)], box)
    yield "exact-quotient", clip([family(dashes=(2.**-126,))], box)
    for i in [1, 2, 4, 12344, 636619]:
        for a in [i*math.pi/2, (i+.5)*math.pi/2]:
            for x in [math.nextafter(a, -math.inf), a, math.nextafter(a, math.inf)]:
                yield "reduction", clip([family(-x, (.4, .3), dy=1.5)], box)
    for sign in (-1., 1.):
        lo, hi = sorted((sign*.3, sign*.4))
        strip = polygon([(-1., lo), (1., lo), (1., hi), (-1., hi)])
        yield "open-end", clip([family(dy=sign*.1)], strip)
    for split in (False, True):
        arcs = ["A " + words(-0., 0., 3., math.tau-i*math.pi, -math.pi if split else -math.tau)
                for i in range(2 if split else 1)]
        yield "clockwise", clip([f], arcs)
    for eps in (0., 2.**-48, -2.**-48, 2.**-47):
        wall = [(14., 20.+eps)]
        for j in range(8):
            wall.extend([(4.+j, 20.-5*j+eps), (4.+j, 15.-5*j+(0. if j == 5 else eps))])
        wall.append((14., -20.+eps))
        yield "stepped-bore", clip([family(3*math.pi/4, dy=1.5)], polygon(wall))
    for bad in [math.nan, math.inf, -math.inf, 100001.]:
        yield "bad-vertex", clip([f], polygon([(bad, 0.), (1., 2.), (0., 1.)]))
    for x, y in [(0., -0.), (1., 1.), (math.ulp(0.), math.ulp(0.))]:
        yield "collapsed", clip([f], polygon([(x, y), (x, y), (0., 1.)]))
    for start, sweep in [(math.inf, math.pi), (0., 0.), (0., math.inf),
                         (1.e6 + 1., math.tau), (0., math.nextafter(math.tau, 0.))]:
        yield "arc", clip([f], ["A " + words(0., 0., 1., start, sweep)])
    for exponent in range(-128, 0):
        for dx in [1., 32768.]:
            yield "phase-limit", clip([family(dx=dx, dy=3., dashes=(2.**exponent, -1.))],
                                      square(.5, 0., 3.))


def sample(i, rng):
    """Vary scale, topology, phase, orientation and spacing on a fixed deterministic stream."""
    a, b = (rng.randint(-120, 120)/8 for _ in range(2))
    r = rng.randint(4, 64)/8
    k = i % 20
    if k < 3:
        width = [rng.random()*r, math.ldexp(r, rng.randrange(-1074, 20)),
                 rng.choice([math.ulp(a), 2*math.ulp(b), -r, r])][k]
        return "pen", "D " + words(a, b, width)
    sign = rng.choice([-1, 1])
    spacing = sign*r/rng.randint(1, 4)
    angle = rng.uniform(-math.tau, math.tau)
    origin = (a + rng.random(), b - rng.random())
    phase = rng.randint(-20, 20)/16
    seq = rng.choice([(), (r/2, -r/4), (-r/3, 0.), (0., r, -r/2, 0., -r, r/2),
                      (-r,), (r/2,), (r/4, 0., -r/2)])
    f = family(angle, origin, phase, spacing, seq)
    box = square(r, a, b, sign < 0)
    inner = square(r/2, a, b, sign > 0)
    if k < 6:
        return "angle", clip([family(rng.uniform(-1.e6, 1.e6), origin, phase, spacing,
                                      seq if k == 3 else ())], box, inner)
    if k == 6:
        return "corners", clip([family(0., (a, b), phase, sign*r/2, seq)], box, inner)
    if k == 7:
        return "holes", clip([f], box, square(r/4, a-r/2, b), square(r/4, a+r/2, b))
    if k == 8:
        return "ordered", clip([f, family(-angle, (a, b), -phase, -spacing)], box)
    if k == 9:
        return "disk", clip([f], circle(r, a, b, sign < 0))
    if k == 10:
        return "annulus", clip([f], circle(r, a, b), circle(r/2, a, b, sign > 0))
    if k == 11:
        height = rng.choice([r, r/2, math.nextafter(r, 0.), math.nextafter(r, math.inf)])
        return "tangent", clip([family(origin=(a, b+height), dy=r, dashes=seq)],
                               circle(r, a, b, True), circle(r/2, a, b))
    if k == 12:
        p = [(a+r*x, b+r*y) for x, y in [(-1, -1), (1, -1), (1, 1), (.5, 1),
                                        (.5, 0), (0, 0), (0, .5), (-1, .5)]]
        return "concave", clip([f], polygon(p[::sign]))
    if k == 13:
        return "bow", clip([f], polygon([(a, b), (a+r, b+r), (a, b+r), (a+r, b)]))
    if k == 14:
        box[-1] = "L " + words(a-r, b+r, a-r, math.nextafter(b-r, math.inf))
        return "open", clip([f], box)
    if k == 15:
        return "far", clip([family(angle, (a, b), 99999., spacing, seq)],
                           square(r, 98000.+a, -92000.+b))
    if k == 16:
        v = rng.randrange(-120, -8)
        return "phase", clip([family(dx=phase, dy=spacing, dashes=(r, 2.**v, -r))], box)
    if k == 17:
        return "vertex", clip([family(origin=(a, b), dy=r/2, dashes=seq)],
                              polygon([(a-r, b), (a, b+r), (a+r, b), (a, b-r)]))
    if k == 18:
        return "skew", clip([f], polygon([(a-r, b-r), (a, b-r), (a+r, b), (a+r/3, b+r)]))
    count = rng.randrange(6, 29)
    star = [(a+r*(1 if j%2 else .5)*math.cos(math.tau*j/count),
             b+r*(1 if j%2 else .5)*math.sin(math.tau*j/count)) for j in range(count)]
    return "star", clip([f], polygon(star))


def run(binary, data):
    """Only the two native calls are timed by each implementation."""
    proc = subprocess.run([binary], input=data, capture_output=True)
    if proc.returncode:
        raise RuntimeError(f"{binary} failed {proc.returncode}\n{proc.stderr.decode()[:2000]}")
    return proc.stdout.splitlines(), int(proc.stderr)


def main():
    """Compare ordered outputs, refusing missing cases and mismatched diagnostics."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("reference", type=Path)
    parser.add_argument("build", nargs="+", type=Path)
    parser.add_argument("--count", type=int, default=100000)
    parser.add_argument("--seed", type=int, default=317850)
    parser.add_argument("--failures", type=Path)
    parser.add_argument("--runs", type=int, default=0,
                        help="alternate sequential programs per batch and report the median")
    parser.add_argument("--save-input", type=argparse.FileType("wb"))
    args = parser.parse_args()
    if args.runs < 0:
        parser.error("runs must be nonnegative")
    rng = random.Random(args.seed)
    probes = list(controls())
    if args.count < len(probes):
        parser.error(f"count must be at least {len(probes)}")
    stream = enumerate(itertools.chain(probes, (sample(i, rng) for i in range(args.count-len(probes)))))
    programs = [p.resolve() for p in [args.reference, *args.build]]
    times = [[0]*max(1, args.runs) for _ in programs]
    digest = hashlib.sha256()
    stats, errors, groups = Counter(), Counter(), Counter()
    mismatches = []
    with ThreadPoolExecutor(max_workers=len(programs)) as pool:
        while batch := list(itertools.islice(stream, 2048)):
            records = [f"{i} {case}\n" for i, (_, case) in batch]
            data = "".join(records).encode()
            if args.save_input:
                args.save_input.write(data)
            if args.runs:
                runs = [None]*len(programs)
                for trial in range(args.runs):
                    order = list(range(len(programs)))
                    if (trial + batch[0][0]//2048) % 2:
                        order.reverse()
                    for j in order:
                        rows, ns = run(programs[j], data)
                        if trial and rows != runs[j][0]:
                            raise RuntimeError(f"non-deterministic results in {programs[j]}")
                        runs[j] = (rows, ns)
                        times[j][trial] += ns
            else:
                runs = list(pool.map(run, programs, itertools.repeat(data)))
            for j, (rows, ns) in enumerate(runs):
                if len(rows) != len(batch):
                    raise RuntimeError(f"output count mismatch for {programs[j]}")
                if not args.runs:
                    times[j][0] += ns
            for row, (i, (group, _)) in enumerate(batch):
                base = runs[0][0][row]
                digest.update(base + b"\n")
                key, kind, *fields = base.split(maxsplit=2)
                if int(key) != i or kind not in [b"N", b"A", b"E", b"M"]:
                    raise RuntimeError("invalid reference record")
                stats[kind.decode()] += 1
                if kind == b"E":
                    errors[fields[0].decode()] += 1
                if kind == b"M":
                    stats["marks"] += int(fields[0].split(maxsplit=1)[0])
                    stats["empty"] += (fields[0] == b"0")
                for j in range(1, len(programs)):
                    actual = runs[j][0][row]
                    if base == actual:
                        continue
                    groups[(programs[j].name, group)] += 1
                    if len(mismatches) < 6:
                        words_a, words_b = base.split(), actual.split()
                        diff = next((pair for pair in itertools.zip_longest(words_a, words_b)
                                     if pair[0] != pair[1]), None)
                        print("first difference", i, group, programs[j].name, diff, base[:76], actual[:76])
                    mismatches.append(records[row])
    if mismatches and args.failures:
        args.failures.write_text("".join(dict.fromkeys(mismatches)))
    print("cases", args.count, dict(stats), "oracle sha256", digest.hexdigest())
    print("diagnostics", dict(errors))
    if args.save_input:
        args.save_input.close()
    if args.runs and not mismatches:
        for p, t in zip(programs, times):
            print(p.name, "call ms", [round(v/1.e6, 3) for v in t],
                  "median", round(statistics.median(t)/1.e6, 3))
    print("differences", len(mismatches), dict(groups))
    return int(bool(mismatches))


if __name__ == "__main__":
    sys.exit(main())
