"""Compare point and datum operations with SolidCore, checking geometric invariants separately."""

import argparse
from collections import Counter
from decimal import Decimal, localcontext
import json
from math import cos, dist, hypot, isfinite, sin
from pathlib import Path
import random
import subprocess

SEED = 766703
NAMES = (
    'Points.unit_direction',
    'Points.point_distance',
    'Points.points_meet',
    'Points.point_bounds_center',
    'Points.point_displacement',
    'Points.centroid_and_mean_radius',
    'Points.polyline_2d_closest_point',
    'Points.line_plane_point',
    'Lines.line_plane_crossing',
    'Lines.line_line_closest',
    'Datums.line_through_points',
    'Datums.centroid',
    'Datums.line_meets_plane',
    'Datums.lines_closest',
    'Datums.planes_meet',
    'Datums.three_planes',
    'Datums.plane_through_line_and_point',
    'Datums.plane_through_points',
    'Datums.plane_through_lines',
    'Datums.midplane',
    'Datums.plane_perpendicular_through_line',
    'Datums.plane_through_point',
    'Datums.plane_at_angle',
    'Datums.plane_along_path',
    'Datums.surface_axis',
    'Datums.surface_centre',
    'Datums.surface_foot_and_normal',
    'Datums.facing_point',
)


def cases(count):
    rng = random.Random(SEED)

    def vector():
        return tuple(rng.randrange(-600, 601)/8 for _ in range(3))

    for index in range(count):
        a, b, c, i, j = [vector() for _ in range(5)]
        angle = rng.uniform(-6., 6.)
        phi = rng.uniform(-3., 3.)
        u, v, w = (cos(phi), sin(phi), 0.), (-sin(phi), cos(phi), 0.), (0., 0., 1.)
        mode = index % 24
        if mode == 1:
            b = a
        elif mode == 2:
            c = tuple(2*y-x for x, y in zip(a, b))
        elif mode == 3:
            i = (0., 0., 0.)
        elif mode == 4:
            j = (0., 0., 0.)
        elif mode == 5:
            j = tuple(-2*x for x in i)
        elif mode == 6:
            j = tuple(y-x for x, y in zip(a, b))
        elif mode == 7:
            j = u
        elif mode == 8:
            i = w
        elif mode == 9:
            b = tuple(x+y for x, y in zip(a, i))
        elif mode in (10, 11):
            a = (0., 0., 0.)
            b = (1.e-6 if mode == 10 else 2.e-5, 0., 0.)
        elif mode in (12, 13):
            j = (1., 0., 1.e-9 if mode == 12 else 1.e-13)
        elif mode == 14:
            w = u
        elif mode == 15:
            w = tuple(-x for x in u)
        elif mode == 16:
            u, v, w = w, u, v
        elif mode == 17:
            i = (1.e-200, -2.e-200, 0.)
        elif mode == 18:
            angle = dist(a, b)+.0001
        yield (a, b, c, u, v, w, i, j), angle


def dot(a, b):
    return sum(x*y for x, y in zip(a, b))


def sub(a, b):
    return tuple(x-y for x, y in zip(a, b))


def check(idx, val, points):
    a, b, c, u, v, w, i, j = points
    if idx == 1:
        with localcontext() as context:
            context.prec = 60
            exact = sum((Decimal(x)-Decimal(y))**2 for x, y in zip(a, b)).sqrt()
            return abs(Decimal(val[0])-exact) <= Decimal(val[1])
    if idx == 0:
        return abs(hypot(*val)-1.) < 1.e-12
    if idx == 9:
        gap = sub([x+val[0]*y for x, y in zip(a, i)], [x+val[1]*y for x, y in zip(b, j)])
        return max(abs(dot(gap, i)), abs(dot(gap, j))) < 1.e-6
    if idx == 6:
        return abs(val[0]-dist(val[1:], i[:2])) < 1.e-9
    if idx in (10, 14, 24, 26):
        return abs(hypot(*val[3:])-1.) < 1.e-10
    if idx in (25, 27):
        return len(val) == 3
    if idx >= 16:
        origin, n, x = val[:3], val[3:6], val[6:]
        if max(abs(dot(n, x)), abs(hypot(*n)-1.), abs(hypot(*x)-1.)) > 1.e-10:
            return False
        required = {16: [a, b], 17: [a, b, c], 18: [a, b], 20: [a], 21: [b], 23: [a]}
        return all(abs(dot(n, sub(p, origin))) < 1.e-5 for p in required.get(idx, []))
    return True


def main(args):
    samples = list(cases(args.count))
    text = ''.join(f"{n} "+' '.join(str(x) for p in row for x in p)+f" {angle}\n"
                   for n, (row, angle) in enumerate(samples))
    if args.inputs:
        args.inputs.write_text(text)
    report = dict(seed=SEED, cases=len(samples), operations=len(samples)*len(NAMES),
                  accepted=Counter(), refused=Counter(), failures=Counter(), peak={}, witnesses=[])
    outputs = []
    for program in [args.reference, args.local]:
        result = subprocess.run([program, '--datum-trial'], input=text, text=True,
                                capture_output=True, check=True, timeout=300)
        lines = result.stdout.splitlines()
        if len(lines) != report['operations']:
            raise RuntimeError((len(lines), result.stderr[-400:]))
        outputs.append(lines)
    for pos, (ref, local) in enumerate(zip(*outputs)):
        case, idx = divmod(pos, len(NAMES))
        name = NAMES[idx]
        a, b = ref.split(), local.split()
        if a[:2] != b[:2] or list(map(int, a[:2])) != [case, idx]:
            raise RuntimeError('output order')
        x, y = list(map(float, a[2:])), list(map(float, b[2:]))
        issue = None
        if not x and not y:
            report['refused'][name] += 1
            continue
        if len(x) != len(y):
            issue = 'decision'
        elif not all(map(isfinite, x+y)):
            issue = 'nonfinite'
        elif not check(idx, y, samples[case][0]):
            issue = 'geometry'
        else:
            # Bounds need to enclose the exact distance but may differ by rounding strategy.
            if idx == 1:
                x, y = x[:1], y[:1]
            error = max(abs(s-t)/max(1., abs(t), abs(s)) for s, t in zip(x, y))
            report['peak'][name] = max(error, report['peak'].get(name, 0.))
            if error > 1.e-8:
                issue = 'difference'
        if issue:
            key = name+'/'+issue
            report['failures'][key] += 1
            if report['failures'][key] <= 2:
                report['witnesses'].append((key, samples[case], ref, local))
        else:
            report['accepted'][name] += 1
    args.output.write_text(json.dumps(report, indent=2, allow_nan=False)+'\n')
    print(report['operations'], report['failures'], sum(report['refused'].values()))
    if report['failures']:
        raise SystemExit(1)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('reference')
    parser.add_argument('local')
    parser.add_argument('output', type=Path)
    parser.add_argument('--count', type=int, default=4608)
    parser.add_argument('--inputs', type=Path)
    args = parser.parse_args()
    if args.count < 1:
        parser.error('use a positive count')
    main(args)
