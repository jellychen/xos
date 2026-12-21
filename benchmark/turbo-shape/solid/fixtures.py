"""Deterministic, nonuniform rational patches for three independent evaluators."""

import argparse
import random
from pathlib import Path


def write(stream, rng, index, grid=0):
    """Generate repeated interior knots, exact breaks, translated nets and asymmetric degrees."""
    if grid:
        pu = pv = index
        nx = ny = grid
    else:
        pu = 1 + index % 16
        pv = 1 + index // 16 % 16
        nx, ny = 11, 10

    def axis(p):
        if grid:
            return [0.] * (p + 1) + [i / 8 for i in range(1, 8)] + [1.] * (p + 1)
        knots = [0.] * (p + 1)
        count = rng.randrange(5)
        for x in range(1, count + 1):
            multiplicity = rng.choice((1, 1, p, max(1, p - 1)))
            knots.extend([(x + rng.uniform(-.18, .18)) / (count + 1)] * multiplicity)
        return knots + [1.] * (p + 1)

    u, v = axis(pu), axis(pv)
    nu, nv = len(u) - pu - 1, len(v) - pv - 1
    print(nu, nv, pu, pv, nx, ny, file=stream)
    print(*u, file=stream)
    print(*v, file=stream)
    offset = 0.0 if grid or index % 13 else 1.e4
    for j in range(nv):
        for i in range(nu):
            w = 1.0 if not grid and index % 7 == 0 else rng.uniform(.25, 2.0)
            print(w * (i - .3 * j + offset), w * (j + .2 * i), w * rng.uniform(-2., 2.), w,
                  file=stream)
    for count, knots in [(nx, u), (ny, v)]:
        stations = [k / (count - 1) for k in range(count)] if grid else [
            0., 1., rng.choice(knots), rng.choice(knots), 0.5, 1.e-9, 1 - 1.e-9,
            *[rng.random() for _ in range(count - 7)]]
        print(*stations, file=stream)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("path", type=Path)
    parser.add_argument("--count", type=int, default=1024)
    args = parser.parse_args()
    args.path.mkdir(exist_ok=True, parents=True)
    rng = random.Random(20261219)
    with (args.path / "random.txt").open("w") as stream:
        for index in range(args.count):
            write(stream, rng, index)
    for degree in [2, 3, 5, 8, 16]:
        with (args.path / f"grid-{degree}.txt").open("w") as stream:
            write(stream, rng, degree, grid=256)


if __name__ == "__main__":
    main()
