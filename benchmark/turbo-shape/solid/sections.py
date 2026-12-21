"""Cross-check rational plane sections and projections using the pinned SolidCore binary."""

import argparse
from bisect import bisect_right
from collections import Counter
import json
from math import cos, dist, isfinite, pi, sin, sqrt
from pathlib import Path
import random
import subprocess

SEED = 173621
NAMES = """plane_section plane_crossings piece_plane_crossings closest_to_ray linear_image
seg_ctrl_aabb_dist2 ordered_nearby_points bspline_closest conic_ellipse_arc curve_interval
zone_tolerance is_big_net plane_relation project_points project_control project_beziers
project_fit project_arcs crossings crossings_spline""".split()


def cases(count):
    rng = random.Random(SEED)
    for i in range(count):
        kind = i % 16
        a = rng.uniform(.1, .4)
        b = rng.uniform(.6, .9)
        heights = [
            [-1., 0., 1., 2.], [0., 0., 0., 0.], [1., 2., 3., 1.],
            [0., 0., 1., -1.], [1., -1., 1., -1.], [-1., 1., 1., -1.],
            [0., 1., -1., 0.], [-1., 1., 0., 0., 0., -1., 1.],
            [a*a, a*a-2*a/3, a*a-4*a/3+1/3, (1-a)**2],
            [a*b, a*b-(a+b)/3, a*b-2*(a+b)/3+1/3, (1-a)*(1-b)],
            [-1., -1., -1., 0., 0., 0., 0.], [-1., 0., 1., 0.],
        ]
        z = heights[kind] if kind < len(heights) else [
            rng.uniform(-4., 4.) for _ in range(rng.randint(6, 12))]
        n = len(z)
        d = 1 if kind in (0, 3, 7, 11) else (3 if kind < 12 else rng.randint(1, 5))
        knots = [0.]*(d+1) + [j/(n-d) for j in range(1, n-d)] + [1.]*(d+1)
        if kind == 10:
            knots = [0.]*4 + [.5]*3 + [1.]*4
        weights = [rng.uniform(.4, 2.5) if kind in (5, 12, 13, 14, 15) else 1. for _ in z]
        pts = [[float(j), rng.uniform(-2., 2.), h] for j, h in enumerate(z)]
        if kind == 11:
            pts[-1] = pts[1]
        if kind >= 12:
            for p in pts:
                p[0] = rng.uniform(-3., 3.)
        x, y = rng.uniform(-3., 3.), rng.uniform(-3., 3.)
        qx, qy = rng.uniform(-3., 5.), rng.uniform(-3., 3.)
        tilt = rng.uniform(-pi, pi)
        c, s = [(1., 0.), (0., 1.), (-1., 0.), (cos(tilt), sin(tilt))][(i//16) % 4]
        angle = [2*pi, -pi, pi/2, rng.uniform(-6., 6.)][i % 4]
        step = [0., 1.e-7, -.01][(i//4) % 3]
        w = [0., .25, .83, 1., .999][i % 5]
        lo, hi = [(0.,1.),(.17,.85),(.8,.2),(.5,.5)][(i//64) % 4] if kind >= 12 else (0.,1.)
        yield [i,n,d,lo,hi,x,y,c,s,angle,step,w,qx,qy,*knots,*weights,
               *(v for pt in pts for v in pt)]


def run(exe, data):
    output = subprocess.run([exe, '--section-trial'], input=data, stdout=subprocess.PIPE, check=True)
    for j, line in enumerate(output.stdout.splitlines()):
        i, op, *values = line.split()
        if divmod(j, len(NAMES)) != (int(i), int(op)):
            raise ValueError(f'invalid row {j}')
        yield list(map(float, values))


def spline(row):
    """Independent de Boor evaluator of the original weighted records."""
    _, n, degree = row[:3]
    knots = row[14:15+n+degree]
    weights = row[15+n+degree:15+2*n+degree]
    xyz = row[15+2*n+degree:]
    poles = [[x*w for x in xyz[3*j:3*j+3]] + [w] for j, w in enumerate(weights)]

    def evaluate(t):
        i = min(n-1, bisect_right(knots, t)-1)
        points = poles[i-degree:i+1]
        for r in range(1, degree+1):
            for j in range(degree, r-1, -1):
                left = knots[i-degree+j]
                f = (t-left)/(knots[i+j+1-r]-left)
                points[j] = [(1.-f)*x+f*y for x, y in zip(points[j-1], points[j])]
        return points[-1]

    return knots, evaluate


def position(h):
    return [x/h[3] for x in h[:3]]


def polynomial(samples):
    """Interpolate the scalar numerator in the power basis on a unit interval."""
    d = len(samples)-1
    poly = [0.]*(d+1)
    for j, value in enumerate(samples):
        term = [value]
        for k in range(d+1):
            if k == j:
                continue
            term = [(d*x-k*y)/(j-k) for x, y in zip([0.] + term, term + [0.])]
        poly = [x+y for x, y in zip(poly, term)]
    return poly


def roots(poly):
    """Find isolated roots by bisecting monotone intervals, including stationary touches."""
    if len(poly) == 1:
        return []
    if len(poly) == 2:
        if poly[1] == 0.:
            return []
        u = -poly[0]/poly[1]
        return [u] if 0. <= u <= 1. else []

    def value(u):
        v = 0.
        for a in reversed(poly):
            v = u*v+a
        return v

    critical = roots([i*c for i, c in enumerate(poly) if i])
    ends = [0., *critical, 1.]
    result = [u for u in ends if abs(value(u)) < 1.e-12]
    for a, b in zip(ends, ends[1:]):
        fa = value(a)
        if fa*value(b) >= 0.:
            continue
        for _ in range(54):
            mid = (a+b)*.5
            if fa*value(mid) > 0.:
                a = mid
            else:
                b = mid
        result.append((a+b)*.5)
    return sorted(result)


def line_hits(row, knots, evaluate):
    """The second curve is a vertical segment covering the entire Y control range."""
    i, n, d = row[:3]
    hits = []
    for j in range(d, n):
        a, b = knots[j:j+2]
        if a == b:
            continue
        samples = [evaluate(a+(b-a)*k/d) for k in range(d+1)]
        coefficients = polynomial([p[0]-row[12]*p[3] for p in samples])
        for u in roots(coefficients):
            t = a+(b-a)*u
            p = position(evaluate(t))
            if i % 4 == 1 and abs(p[2]) > 1.e-7:
                continue
            if all(dist(p[:2], q[:2]) > 1.e-7 for _, q in hits):
                hits.append((t, p))
    return hits


def audit(row, outputs, flags, totals, errors):
    """Audit witness positions, analytic roots and discrepancies without calling either kernel."""
    i, n, d = row[:3]
    knots, evaluate = spline(row)

    def check(key, ok):
        totals[key] += 1
        if not ok:
            errors.setdefault(key, []).append(i)

    section = outputs[0]
    if i % 16 in (4, 8):
        t = .5 if i % 16 == 4 else sqrt(row[-3*n+2])
        p = position(evaluate(t))
        check('multiple_root', len(section) == 5 and section[:2] == [0., 1.] and
              abs(p[2]) < 1.e-12 and dist(p[:2], section[2:4]) <= 1.e-8)
    elif d == 1 and i % 16 >= 12 and row[3:5] == [0., 1.]:
        points = [position(evaluate(t)) for t in knots[1:-1]]
        expected = []
        for a, b in zip(points, points[1:]):
            if a[2]*b[2] < 0.:
                f = a[2]/(a[2]-b[2])
                expected.extend((1.-f)*x+f*y for x, y in zip(a[:2], b[:2]))
        check('linear_section', len(section) == len(expected)+3 and
              dist(section[2:-1], expected) < 1.e-8)

    ray = outputs[3]
    if i % 7:
        def distance(p):
            return dist(p, [row[12], row[13], max(p[2], row[5])])

        if len(ray) != 8:
            check('forward_ray', False)
        else:
            p = position(evaluate(ray[0]))
            check('forward_ray', 0. <= ray[0] <= 1. and dist(p, ray[1:4]) <= 1.e-9 and
                  dist(ray[4:7], [row[12], row[13], max(p[2], row[5])]) <= 1.e-9 and
                  abs(distance(p)-ray[7]) <= 1.e-9)
            if 3 in flags:
                dense = min(distance(position(evaluate(j/2048))) for j in range(2049))
                check('ray_difference', len(flags[3]) == 8 and ray[7] <= dense+1.e-9 and
                      ray[7] < flags[3][-1])

    hits = line_hits(row, knots, evaluate)
    check('representation', outputs[18] == outputs[19])
    actual = outputs[18]
    check('crossing_count', bool(actual) and actual[0] == len(hits) and len(actual) == 1+8*len(hits))
    for j, (t, p) in enumerate(hits):
        v = actual[1+8*j:9+8*j]
        check('crossing_location', len(v) == 8 and abs(t-v[0]) <= 1.e-8 and
              abs((p[1]+4.)/8.-v[1]) <= 1.e-8 and dist(v[2:5], p) <= 1.e-8 and
              dist(v[5:], [row[12], p[1], 0.]) <= 1.e-8)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('reference', type=Path)
    parser.add_argument('candidate', type=Path)
    parser.add_argument('output', type=Path)
    parser.add_argument('--count', type=int, default=4096)
    parser.add_argument('--inputs', type=Path)
    args = parser.parse_args()
    inputs = list(cases(args.count))
    totals, errors = Counter(), {}
    data = ''.join(' '.join(map(str, row))+'\n' for row in inputs).encode()
    if args.inputs:
        args.inputs.write_bytes(data)
    stats = {k: dict(agree=0, both_empty=0, refusal=0, size=0, numeric=0,
                     max_scaled=0., kinds=Counter(), examples=[]) for k in NAMES}
    count = 0
    streams = run(args.reference, data), run(args.candidate, data)
    for j, (a, b) in enumerate(zip(*streams, strict=True)):
        i, op = divmod(j, len(NAMES))
        if op == 0:
            outputs, flags = [], {}
        outputs.append(b)
        count += 1
        if not all(map(isfinite, a+b)):
            raise ValueError(f'nonfinite record {i} {op}')
        r = stats[NAMES[op]]
        if not a and not b:
            result = 'both_empty'
        elif not a or not b:
            result = 'refusal'
        elif len(a) != len(b):
            result = 'size'
        else:
            error = max(abs(x-y)/max(1., abs(x), abs(y)) for x, y in zip(a, b))
            r['max_scaled'] = max(error, r['max_scaled'])
            result = 'agree' if error <= 1.e-8 else 'numeric'
        r[result] += 1
        if result not in ('agree', 'both_empty'):
            flags[op] = a
            r['kinds'][i % 16] += 1
            if len(r['examples']) < 3:
                r['examples'].append(dict(id=i, reference=a[:12], candidate=b[:12]))
        if op == len(NAMES)-1:
            audit(inputs[i], outputs, flags, totals, errors)
    if count != args.count*len(NAMES) or not count:
        raise ValueError('incomplete comparison')
    delta = sum(r['refusal']+r['numeric']+r['size'] for r in stats.values())
    report = dict(seed=SEED, cases=args.count, comparisons=count, differences=delta,
                  operations=stats, independent=dict(checks=totals, failures=errors))
    args.output.write_text(json.dumps(report, indent=2, allow_nan=False)+'\n')
    print(count, 'comparisons,', delta, 'differences')
    for key, r in stats.items():
        if r['examples']:
            print(key, r['refusal'], r['size'], r['numeric'], r['max_scaled'], dict(r['kinds']))
    print(totals, {k: v[:8] for k, v in errors.items()})
    if delta or errors:
        raise SystemExit(1)


if __name__ == '__main__':
    main()
