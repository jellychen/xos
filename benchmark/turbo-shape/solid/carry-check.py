"""Compare planar carry-on bevels with independent SMLib bodies and analytic sections."""

import argparse
from collections import Counter
import csv
from hashlib import sha256
from math import atan2, cos, dist, isfinite, radians, sin
from pathlib import Path
import random
import subprocess


def native_cases():
    """Include the exact support width, successful fits and overflows on both sides of it."""
    for wedge in (90., 91.5, 97., 103.125, 110., 120., 126., 135.):
        for d in (.5, 2., 5., 9., 9.9, 10., 10.1, 12., 15., 19., 21.):
            yield wedge, 0, d, 0., 0
    rng = random.Random(719431)
    for _ in range(424):
        yield rng.uniform(90., 135.), 0, rng.uniform(.2, 19.8), 0., 0


def sides_cases():
    """Vary the requested face and side law, keeping the wall contact below its upper end."""
    rng = random.Random(72719)
    for _ in range(2500):
        wedge = rng.uniform(90., 135.)
        angle = radians(wedge)
        wall, plate = rng.uniform(.5, 19.), rng.uniform(.5, 30.)
        for flip, x, y in ((0, wall, plate), (1, plate, wall)):
            yield wedge, 1, x, y, flip
            yield wedge, 2, x, atan2(y * sin(angle), x - y * cos(angle)), flip


def section(case):
    """Integrate the polygon in SolidCraft's walled_plate independently of the kernel."""
    degrees, mode, first, second, flip = case
    angle = radians(degrees)
    if mode == 0:
        second = first
    elif mode == 2:
        second = first * sin(second) / sin(angle + second)
    wall, plate = (second, first) if flip else (first, second)
    if wall >= 20. and plate > 10.:
        return None
    side = [(0., 0.), (30., 0.)]
    if plate < 10.:
        side.extend(((30., 10.), (20. + plate, 10.)))
    else:
        side.append((30., 10. + (plate - 10.) * wall * sin(angle) / (plate - wall * cos(angle))))
    high = 10. + 20. * sin(angle)
    side.extend(((20. + wall * cos(angle), 10. + wall * sin(angle)),
                 (20. + 20. * cos(angle), high), (0., high)))
    perimeter = sum(dist(p, q) for p, q in zip(side, side[1:] + side[:1]))
    area = .5 * sum(x * v - y * u for (x, y), (u, v) in zip(side, side[1:] + side[:1]))
    vertices = [(x, y, z) for x, y in side for z in (0., 20.)]
    return (len(vertices), 3 * len(side), len(side) + 2), 2. * area + 20. * perimeter, 20. * area, vertices


def decode(result):
    """Keep refusal, topology, area, volume and every spatial vertex separate."""
    if result == ["refused"]:
        return None
    counts = tuple(map(int, result[:3]))
    area, volume, *coords = map(float, result[3:])
    if (len(coords) != 3 * counts[0] or counts[0] - counts[1] + counts[2] != 2 or
            not all(map(isfinite, [area, volume, *coords])) or min(area, volume) <= 0.):
        raise ValueError(("malformed solid", result))
    return counts, area, volume, [tuple(coords[i:i + 3]) for i in range(0, len(coords), 3)]


def errors(local, wanted):
    """Match vertices one-to-one without assuming either kernel's numbering."""
    if local is None or wanted is None:
        if local is not wanted:
            raise ValueError(("refusal mismatch", local, wanted))
        return (0., 0., 0.)
    if local[0] != wanted[0]:
        raise ValueError(("topology mismatch", local[0], wanted[0]))
    free = wanted[3].copy()
    max_distance = 0.
    for p in local[3]:
        i = min(range(len(free)), key=lambda j: dist(p, free[j]))
        max_distance = max(max_distance, dist(p, free.pop(i)))
    return abs(local[1] - wanted[1]), abs(local[2] - wanted[2]), max_distance


def compare(local, source, cases, writer=None):
    """Validate the input order and preserve the original refusal counts."""
    data = "".join(" ".join(map(str, (i, *case))) + "\n" for i, case in enumerate(cases)).encode()
    rows = subprocess.check_output([local, "--compare"], input=data, timeout=300).decode().splitlines()
    upstream = (subprocess.check_output([source], input=data, timeout=300).decode().splitlines()
                if source else [None] * len(cases))
    counts = Counter()
    limits = (1.e-7, 1.e-7, 1.e-8)
    maxima = [0.] * len(limits)
    native_maxima = maxima.copy()
    for i, (case, row, original) in enumerate(zip(cases, rows, upstream, strict=True)):
        key, *values = row.split()
        if int(key) != i:
            raise ValueError(("out-of-order local", i, key))
        result = decode(values)
        expected = [section(case)]
        if original:
            key, status, *values = original.split()
            if int(key) != i:
                raise ValueError(("out-of-order source", i, key))
            counts[f"smlib_{status}"] += 1
            expected.append(decode(values))
        counts["refused" if not result else "closed"] += 1
        for order, reference in enumerate(expected):
            try:
                diff = errors(result, reference)
            except ValueError as exc:
                raise ValueError((i, case, exc)) from exc
            if any(value > limit for value, limit in zip(diff, limits)):
                raise ValueError((i, case, "outside tolerance", diff))
            maxima = list(map(max, maxima, diff))
            if order == 1:
                native_maxima = list(map(max, native_maxima, diff))
                if writer is not None:
                    fields = diff if result else (None, None, None)
                    writer.writerow([i, case[0], case[2], status,
                                     "closed" if result else "refused", *fields])
    if source:
        print(f"SMLib max_abs_area_volume_vertex={native_maxima}")
    print(f"cases={len(cases)} sha256={sha256(data).hexdigest()} counts={dict(counts)} "
          f"max_area_volume_vertex={maxima}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("local", type=Path, help="Compiled solid-carry-compare executable")
    parser.add_argument("upstream", type=Path, help="Compiled carry-smlib executable")
    parser.add_argument("--csv", type=Path, help="Write the per-input SMLib comparison")
    args = parser.parse_args()
    local, upstream = args.local.resolve(), args.upstream.resolve()
    subprocess.run([local], check=True, timeout=60)
    if args.csv:
        with args.csv.open("w", newline="") as stream:
            writer = csv.writer(stream, lineterminator="\n")
            writer.writerow(["id", "wedge_deg", "setback", "direct_status", "checked_result",
                             "max_abs_area", "max_abs_volume", "max_vertex_distance"])
            compare(local, upstream, list(native_cases()), writer)
    else:
        compare(local, upstream, list(native_cases()))
    compare(local, None, list(sides_cases()))


if __name__ == "__main__":
    main()
