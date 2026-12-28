"""Compare SMLib skinning of synchronized and nonsynchronized cross sections."""

import argparse
from itertools import chain
from pathlib import Path
import random
import runpy


replay = runpy.run_path(str(Path(__file__).with_name("revolution.py")))
number = replay["number"]


def rows(count, compatible):
    rng = random.Random(0x1AB5E)
    groups = ["bezier", "polynomial", "rational", "constant", "stationary", "prune", "line"]
    if not compatible:
        groups.extend(["elevate", "insert", "close", "interval", "mixed"])
    for i in range(count):
        if i and i % 10000 == 0:
            print(f"{i} skins compared", flush=True)
        group = groups[i % len(groups)]
        n = rng.choice([2, 3, 4, 5, 6, 7, 8, 12])
        degree = rng.randint(1, 3)
        axis = 0 if compatible else rng.randrange(2)
        fields = [degree, n, axis]
        common = rng.randint(1, 5)
        z = 0.
        for j in range(n):
            z += rng.uniform(.875, 1.25)
            d = rng.randint(1, 4) if group in ("elevate", "mixed") else common
            knots = []
            a, b = 0., 1.
            if group in ("polynomial", "rational", "constant"):
                knots = [.375]*min(2, d)
            elif group == "interval":
                a, b = -j, n+1
                knots = [a+(b-a)*.375]
            elif group == "line":
                d = 1
            elif group == "insert":
                knots = [.25, .625] if j % 2 == 1 else [.5]*d
            elif group == "mixed":
                knots = [.25, .5] if j % 2 == 1 else [.5, .75]
            elif group == "close":
                knots = [.33+rng.uniform(-.0002, .0002)]*rng.randint(1, d)
            size = len(knots)+d+1
            fields.extend([d, size])
            values = [a]*(d+1) + knots + [b]*(d+1)
            for k in range(size):
                p = [k+rng.uniform(-.25, .25), rng.uniform(-2., 2.), z]
                if group == "stationary" and k == 0:
                    p = [0., 0., 0.]
                w = 1.
                if group in ("rational", "mixed"):
                    w = rng.uniform(.95, 1.05)
                elif group == "constant":
                    w = .77
                elif group == "prune":
                    w = rng.uniform(.875, .87599)
                values.extend([*p, w])
            fields.extend(map(number, values))
        yield group, (" ".join(map(str, fields))+"\n").encode()


def limits():
    """Include stationary profiles, repeated levels and inadmissible fitted weights."""
    for n in (2, 3, 4, 5, 7, 9):
        for degree in (1, 2, 3):
            for mode in ("zero", "short", "repeat", "alternating", "unequal"):
                fields = [degree, n, 0]
                for j in range(n):
                    z = {"zero": 0., "short": j * 1.e-9, "repeat": max(1., j)}.get(mode, j)
                    w = 1.
                    if mode == "alternating":
                        w = .1 if j % 2 else 10.
                    elif mode == "unequal":
                        w = .9999 if j % 2 else .1
                    fields.extend([1, 2, *map(number, (0., 0., 1., 1., 0., 0., z, 1.,
                                                       1., 0., z, w))])
                yield mode, (" ".join(map(str, fields))+"\n").encode()


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("serial", "parallel", "smlib", "output"):
        parser.add_argument(key, type=Path)
    parser.add_argument("--count", type=int, default=100090)
    parser.add_argument("--timing", type=Path)
    parser.add_argument("--compatible", action="store_true")
    args = parser.parse_args()
    if args.count < 102:
        parser.error("include every profile family and 90 limit cases")
    replay["run"](args, chain(rows(args.count-90, args.compatible), limits()),
                  ("--compatible",) if args.compatible else ())
