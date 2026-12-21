"""Compare pinned SolidCore operations against the independent C++ curve kernel."""

import argparse
import json
from math import dist, isfinite, pi
from pathlib import Path
import random
import subprocess

NAMES = """arc_length point_at_arc_length length_and_midpoint ellipse_length_in_plane
arc_through curve_at curve_points edge_line edge_circle point_along_edge curve_circle
point_along_curves arc_curve check_control homogeneous_controls reversed_metadata
check_periodic natural_spans fit_beziers fit_splines spline spline_degree spline_knots
spline_control spline_point spline_derivatives""".split()
SEED = 1957663


def cases(count):
    rng = random.Random(SEED)
    for i in range(count):
        r = 10 ** rng.uniform(-1, 2)
        sweep = rng.uniform(.15, 2*pi - .02)
        minor = r * rng.uniform(.01, 1.)
        fraction = [0., 1., -.1, 1.1, rng.random()][i % 5]
        distance = [0., -1., 5000., rng.uniform(.01, 3.)][i % 4]
        reverse, closed = (i // 4) % 2, (i // 8) % 2
        limit = rng.choice([3, 4, 5, 8, 16, 256])
        degree = rng.randint(1, 7)
        n = degree + rng.randint(1, 8)
        spans = n - degree
        knots = [0.] * (degree+1) + [j/spans for j in range(1, spans)] + [1.] * (degree+1)
        weights = [1. if i % 3 == 0 else rng.uniform(.25, 3.) for _ in range(n)]
        pts = [[rng.uniform(-10, 10) for _ in range(3)] for _ in range(n)]
        if closed and i % 7 and n > 3:
            pts[-1] = pts[0]
        if i % 31 == 0 and n > 3:
            pts[2] = pts[1]
        t = rng.choice([rng.random(), knots[rng.randrange(degree,n+1)], 1., 0.])
        lo, hi = [(0.,1.),(.17,.83),(.5,.5),(.7,.3),(0.,.8)][(i//7) % 5]
        yield [i, r, sweep, minor, fraction, distance, reverse, closed, limit, degree, n,
               t, lo, hi, *knots, *weights, *(v for p in pts for v in p)]


def run(binary, data):
    rows = subprocess.run([binary, '--curve-trial'], input=data, stdout=subprocess.PIPE,
                          check=True).stdout.splitlines()
    for index, line in enumerate(rows):
        a, b, *row = line.split()
        if divmod(index, len(NAMES)) != (int(a), int(b)):
            raise ValueError(f'bad record at {index}')
        yield list(map(float, row))


def independent(binary, data):
    """Separate instrumented pass using de Boor interpolation and composite Gauss rules."""
    audit = subprocess.run([binary, '--curve-residuals'], input=data, stdout=subprocess.PIPE,
                           check=True).stdout.splitlines()
    counts = [0, 0, 0]
    failures = [0, 0, 0]
    wrong_end = []
    errors = [0., 0., 0.]
    for i, row in enumerate(audit):
        index, *values = row.split()
        if int(index) != i or len(values) != 7:
            raise ValueError(f'bad geometric audit row {i}')
        if int(values[6]):
            wrong_end.append(i)
        for j in range(3):
            counts[j] += int(values[j])
            error = float(values[j+3])
            if not isfinite(error) or error < 0:
                raise ValueError(f'bad geometric residual {i} {j}')
            exceeded = error >= 1.e-8 if j == 0 else error > 1.e-8
            failures[j] += int(exceeded)
            errors[j] = max(errors[j], error)
    if len(audit) != data.count(b'\n'):
        raise ValueError('incomplete geometric audit')
    result = {name: dict(accepted=n, max_length_residual=e, outside_threshold=f)
              for name, n, e, f in zip((NAMES[0], NAMES[2], NAMES[1]), counts, errors, failures)}
    result[NAMES[1]]['wrong_end_indices'] = wrong_end
    return result


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('reference', type=Path)
    p.add_argument('candidate', type=Path)
    p.add_argument('output', type=Path)
    p.add_argument('--inputs', type=Path)
    p.add_argument('--count', type=int, default=4096)
    args = p.parse_args()
    rows = list(cases(args.count))
    data = ''.join(' '.join(map(str, row))+'\n' for row in rows).encode()
    if args.inputs:
        args.inputs.write_bytes(data)
    stats = {name: dict(agree=0, both_empty=0, shape=0, refusal=0, numeric=0,
                        max_scaled=0., examples=[]) for name in NAMES}
    audit = independent(args.candidate, data)
    count = 0
    for j, (a, b) in enumerate(zip(run(args.reference, data), run(args.candidate, data), strict=True)):
        count += 1
        case, op = divmod(j, len(NAMES))
        name = NAMES[op]
        report = stats[name]
        if not all(map(isfinite, a+b)):
            raise ValueError(f'nonfinite {case} {name}')
        if not a and not b:
            reason = 'both_empty'
        elif not a or not b:
            reason = 'refusal'
        elif len(a) != len(b):
            reason = 'shape'
        else:
            error = max(abs(x-y)/max(1.,abs(x),abs(y)) for x,y in zip(a,b))
            report['max_scaled'] = max(report['max_scaled'], error)
            reason = 'agree' if error <= 1.e-8 else 'numeric'
        if op in (1, 2) and reason in ('refusal', 'numeric'):
            if not a:
                category = 'reference_empty'
            elif not b:
                category = 'candidate_empty'
            elif dist(a[1:4], b[1:4]) <= 1.e-5:
                category = 'position_within_1e_5'
            else:
                start = -3*rows[case][10]
                category = ('reference_at_first_pole' if
                            dist(a[1:4], rows[case][start:start+3]) < 1.e-8 else 'other')
            if category == 'position_within_1e_5':
                report[category] = report.get(category, 0) + 1
            else:
                report.setdefault(category, []).append(case)
        report[reason] += 1
        if reason in ('refusal', 'shape', 'numeric') and len(report['examples']) < 3:
            report['examples'].append(dict(id=case, reference=a[:10], candidate=b[:10]))
    if count != args.count * len(NAMES) or not count:
        raise ValueError('incomplete comparison')
    differences = sum(row['shape']+row['refusal']+row['numeric'] for row in stats.values())
    result = dict(seed=SEED, cases=args.count, comparisons=count, differences=differences,
                  operations=stats, independent=audit)
    args.output.write_text(json.dumps(result, indent=2, allow_nan=False)+'\n')
    print(count, 'comparisons,', differences, 'differences')
    for name,row in stats.items():
        if row['examples']:
            print(name, row['shape'], row['refusal'], row['numeric'], row['max_scaled'],
                  row['examples'][0]['id'])
    print('independent', audit)
    if differences or audit[NAMES[1]]['wrong_end_indices'] or any(
            row['outside_threshold'] for row in audit.values()):
        raise SystemExit(1)


if __name__ == '__main__':
    main()
