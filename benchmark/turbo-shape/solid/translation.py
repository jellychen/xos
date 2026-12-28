"""Replay the untrimmed SMLib translation branch in both native build configurations."""

import argparse
from pathlib import Path
import random
import runpy


tensor = runpy.run_path(str(Path(__file__).with_name("revolution.py")))


def rows(count):
    """Vary degrees, interior knot multiplicities, weights and trajectory origins independently."""
    rng = random.Random(0x07E225)
    kinds = ("polynomial", "profile", "trajectory", "rational", "offset", "stationary")
    for i in range(count):
        group = i % len(kinds)
        u = rng.randint(1, 9)
        v = rng.randint(1, 9)
        n, m = u + rng.randint(1, u+1), v + rng.randint(1, v+1)
        if i % 47 == 0:
            u, n = 16, 33
        shift = 1.e7 if group == 4 else 0.
        data = [u, n, v, m]
        for side, size in enumerate((n, m)):
            for j in range(size):
                point = [rng.uniform(-15., 18.) for _ in range(3)]
                if group == 5 and side:
                    point = [0., 0., 0.]
                point[0] += shift if not side else -shift
                point.append(rng.uniform(.125, 2.) if group in (side+1, 3, 4) else 1.)
                data.extend(map(tensor["number"], point))
        yield kinds[group], (" ".join(map(str, data)) + "\n").encode()


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("serial", "parallel", "smlib", "output"):
        parser.add_argument(key, type=Path)
    parser.add_argument("--count", type=int, default=100000)
    parser.add_argument("--timing", type=Path)
    args = parser.parse_args()
    if args.count < 540:
        parser.error("include all trajectory and section groups")
    tensor["run"](args, rows(args.count), ("--translate",))
