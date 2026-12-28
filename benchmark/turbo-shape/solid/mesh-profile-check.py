"""Compare fitted arc walls and their material measures to SolidCore and closed forms."""

import argparse
import collections
import csv
import hashlib
import math
from pathlib import Path
import runpy
import subprocess


suite = runpy.run_path(str(Path(__file__).with_name("mesh-fit-check.py")))


def arc(x, y, r, a, sweep, n):
    """Sample a signed arc including both endpoints."""
    return [(x + r * math.cos(a + sweep * i / n), y + r * math.sin(a + sweep * i / n))
            for i in range(n + 1)]


def prism(points, height):
    """Triangulate the cap of a simple counterclockwise polygon, including concave cuts."""
    def turn(a, b, c):
        x, y = points[a]
        u, v = points[b]
        s, t = points[c]
        return (u - x) * (t - y) - (v - y) * (s - x)

    n = len(points)
    live = list(range(n))
    triangles = []
    while len(live) > 2:
        for i, b in enumerate(live):
            a, c = live[i - 1], live[(i + 1) % len(live)]
            if turn(a, b, c) <= 1e-9:
                continue
            if any(min(turn(a, b, k), turn(b, c, k), turn(c, a, k)) >= -1e-9
                   for k in live if k not in (a, b, c)):
                continue
            triangles.extend([(a, c, b), (a+n, b+n, c+n)])
            del live[i]
            break
        else:
            raise ValueError("invalid cap")
    for i in range(n):
        j = (i + 1) % n
        triangles.extend([(i, j, j+n), (i, j+n, i+n)])
    return [(x, y, z) for z in (0., height) for x, y in points], triangles


def plate(n, height, radius, half):
    """Build a square plate around a polygonal bore, preserving cap subdivisions."""
    circle = arc(0., 0., 1., math.pi / 4, math.tau, n)[:-1]
    outer = [(x * half / max(abs(x), abs(y)), y * half / max(abs(x), abs(y)))
             for x, y in circle]
    inner = [(x * radius, y * radius) for x, y in circle]
    _, faces = suite["tube"](n, height)
    return [(x, y, z) for z in (0., height) for x, y in outer + inner], faces


def profiles(seed):
    """Return raw geometry, area, perimeter and certified angular spacing."""
    r = 2. + (seed % 5) * .25
    h = 2.5 + seed * .125
    n = (4, 6, 8, 12)[seed % 4]
    pi = math.pi
    step = pi / (2 * n)
    cut = arc(10., 12., r, 0., -pi, 2*n)
    notch = [(0., 0.), (20., 0.), (20., 12.)] + cut + [(0., 12.)]
    yield "notch", prism(notch, h), 240 - .5*pi*r*r, 64 + (pi-2)*r, r, step, h
    corner = [(0., 0.), (20., 0.), (20., 12.-r)]
    corner += arc(20.-r, 12.-r, r, 0., .5*pi, n)[1:] + [(0., 12.)]
    yield "quarter", prism(corner, h), 240 + (.25*pi-1)*r*r, 64 + (.5*pi-2)*r, r, step, h
    upper = arc(14., 5., r, -.5*pi, pi, 2*n)
    lower = arc(4., 5., r, .5*pi, pi, 2*n)
    yield "slot", prism(upper + lower, h), 20*r+pi*r*r, 20+2*pi*r, r, step, h
    half = arc(0., 0., r, 0., pi, 2*n)
    yield "half", prism(half, h), .5*pi*r*r, (pi+2)*r, r, step, h
    yield "plate", plate(4*n, h, r, 7.), 196-pi*r*r, 56+2*pi*r, r, step, h
    hard = [(0., 0.), (10., 0.)] + arc(10., 6., r, 0., .5*pi, 3) + [(0., 6.+r)]
    yield "short", prism(hard, h), None, None, r, step, h


def cases(rounds, start=0):
    """Test both sides of the chord threshold at multiple scales and placements."""
    for seed in range(start, start + rounds):
        for name, (points, faces), area, perimeter, r, step, h in profiles(seed):
            shift = (seed * 3., seed * -1.25, seed * .25)
            k = seed % 3
            p = [tuple(a+b for a, b in zip(v[k:] + v[:k], shift)) for v in points]
            if seed % 2:
                faces = [(a, c, b) for a, b, c in reversed(faces)]
            deviation = r * (1. - math.cos(.5*step))
            for fit in (False, True):
                tol = deviation * (1.1 if fit else .9)
                if area and fit:
                    expected = (2.*area + perimeter*h, area*h)
                else:
                    polygon = 0.
                    length = 0.
                    for i, j, l in faces:
                        if all(points[t][2] == 0. for t in (i, j, l)):
                            a, b, c = points[i], points[j], points[l]
                            polygon += .5*abs((b[0]-a[0])*(c[1]-a[1])-(b[1]-a[1])*(c[0]-a[0]))
                        elif points[i][2] == points[j][2] == 0.:
                            length += math.dist(points[i], points[j])
                        elif points[i][2] == points[l][2] == 0.:
                            length += math.dist(points[i], points[l])
                        elif points[j][2] == points[l][2] == 0.:
                            length += math.dist(points[j], points[l])
                    expected = (2.*polygon + length*h, polygon*h)
                yield (name + ("-high" if fit else "-low"), "C", tol, p, faces), (expected, r, step, h)


def measure(row, data, dimensions):
    """Integrate the analytic slot, subtracting only measured chords left at its seam."""
    ideal, radius, angle, height = dimensions
    if not data:
        return math.inf, math.inf, -1
    name, _, tolerance, points, _ = row
    area, volume = ideal
    count = 0
    if name == "slot-high":
        base = points[:len(points) // 2]
        retained = set()
        for i in range(6, len(data), 3):
            v = data[i:i+3]
            distance, j = min((math.dist(p, v), j) for j, p in enumerate(points))
            if distance > 1e-7:
                raise ValueError("new slot corner outside the sampled profile")
            if j < len(base):
                retained.add(j)
        for j in retained:
            k = (j + 1) % len(base)
            if k in retained and math.dist(base[j], base[k]) < radius:
                count += 1
        if count > 3:
            raise ValueError("a fit of four or more consecutive chords was lost")
        loss = count * radius**2 * (angle - math.sin(angle)) / 2.
        edge_loss = count * radius * (angle - 2. * math.sin(angle / 2.))
        area -= 2. * loss + height * edge_loss
        volume -= height * loss
        if loss > tolerance * math.tau * radius:
            raise ValueError("slot area outside the profile tolerance")
    measured = data[4:6]
    error = max(abs(v-w)/w for v, w in zip(measured, (area, volume)))
    nominal = max(abs(v-w)/w for v, w in zip(measured, ideal))
    return error, nominal, count


def main():
    """Compare the two kernels without allowing deviations to pass as exact matches."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("local", type=Path)
    parser.add_argument("--jobs", type=int, default=1, help="parallel reference drivers")
    parser.add_argument("--rounds", type=int, default=16)
    source = parser.add_mutually_exclusive_group(required=True)
    source.add_argument("--native", type=Path)
    source.add_argument("--reuse", type=Path)
    parser.add_argument("--save", type=Path)
    parser.add_argument("--csv", type=Path)
    parser.add_argument("--strict", action="store_true")
    args = parser.parse_args()
    if args.rounds < 1:
        parser.error("positive round count required")
    rows, expected = zip(*cases(args.rounds))
    inputs = suite["encode"](rows).encode()
    if args.native:
        ref = suite["reference"](args.native, inputs, args.jobs)
    else:
        if args.reuse.with_suffix(".in").read_bytes() != inputs:
            raise ValueError("different input stream")
        ref = args.reuse.with_suffix(".ref").read_bytes()
    if args.save:
        args.save.with_suffix(".in").write_bytes(inputs)
        args.save.with_suffix(".ref").write_bytes(ref)
    out = subprocess.check_output([args.local, "--compare"], input=inputs, timeout=300)
    records = list(suite["compare"](rows, ref.decode(), out.decode()))
    for record, line, goal in zip(records, out.splitlines(), expected, strict=True):
        _, data = suite["tokens"](line.decode(), record["id"])
        error, nominal, chords = measure(rows[record["id"]], data, goal)
        record.update(measure_error=error, ideal_error=nominal, slot_chords=chords)
    print("sha256", *(hashlib.sha256(raw).hexdigest() for raw in (inputs, ref, out)))
    for name in dict.fromkeys(row[0] for row in rows):
        group = [k for k in records if k["scenario"] == name]
        print(name, dict(collections.Counter(k["result"] for k in group)),
              "worst", max(k["measure_error"] for k in group))
    if args.csv:
        with args.csv.open("w", newline="") as target:
            fields = list(dict.fromkeys(key for row in records for key in row))
            writer = csv.DictWriter(target, fields, lineterminator="\n")
            writer.writeheader()
            writer.writerows(records)
    if any(row["measure_error"] > 1e-8 or (args.strict and row["result"] != "within")
           for row in records):
        raise SystemExit(1)


if __name__ == "__main__":
    main()
