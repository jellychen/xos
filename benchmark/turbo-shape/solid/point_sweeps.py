"""Measure native point sweeps against independent section integrals and the pinned kernels."""

import argparse
from collections import Counter
from concurrent.futures import ThreadPoolExecutor
import json
from math import dist, fsum, hypot, isfinite, sqrt
from pathlib import Path
import random
import statistics
import subprocess

from helices import QUAD, errors

SEED = 882751
NAMES = ('elbow', 'duct', 'taper_corner', 'scale', 'twist', 'guide', 'stretch', 'two_guides',
         'direction', 'translate_spline', 'follow_spline')


def hermite(points):
    """Return the nonuniform Hermite data for the ideal spline."""
    lengths = [sqrt(dist(p, q)) for p, q in zip(points, points[1:])]
    secants = [tuple((b-a)/h for a, b in zip(p, q))
               for p, q, h in zip(points, points[1:], lengths)]
    slopes = [secants[0]]
    for i in range(1, len(secants)):
        a, b = lengths[i-1:i+1]
        slopes.append(tuple((b*u+a*v)/(a+b) for u, v in zip(secants[i-1], secants[i])))
    slopes.append(secants[-1])
    return lengths, secants, slopes


def runs_between_breaks(points):
    """Count maximal segments joined at continuous speed or matching curvature."""
    lengths, secants, slopes = hermite(points)
    count = 1
    for i in range(1, len(lengths)):
        if lengths[i-1] == lengths[i]:
            continue
        # One-sided second derivatives in the centripetal parameter.
        before = [(2*u+4*v-6*s)/lengths[i-1] for u, v, s in
                  zip(slopes[i-1], slopes[i], secants[i-1])]
        after = [(6*s-4*u-2*v)/lengths[i] for u, v, s in
                 zip(slopes[i], slopes[i+1], secants[i])]
        jump = [x-y for x, y in zip(after, before)]
        tangent = slopes[i]
        along = fsum(x*y for x, y in zip(jump, tangent))/hypot(*tangent)**2
        count += hypot(*(x-along*y for x, y in zip(jump, tangent))) > 1e-9
    return count


def arc_length(points):
    """Integrate the analytic Hermite derivative using the nonuniform secant form."""
    lengths, secants, slopes = hermite(points)
    result = 0.
    for i, h in enumerate(lengths):
        for t, w in QUAD:
            speed = [6*t*(1-t)*s+(3*t*t-4*t+1)*u+(3*t*t-2*t)*v
                     for s, u, v in zip(secants[i], slopes[i], slopes[i+1])]
            result += h*w*hypot(*speed)
    return result


def cases(count, family):
    rng = random.Random(SEED)
    for i in range(count):
        kind = NAMES.index(family) if family else i % len(NAMES)
        x, y = rng.randint(4, 24)/16, rng.randint(4, 24)/16
        height = rng.randint(96, 288)/8
        pts = [(0., 0., 0.), (0., 0., height)]
        scale = rng.choice([k for k in range(10, 25) if k != 16])/16 if 2 <= kind <= 8 else 1.
        twist = rng.randint(-96, 96)/64 if kind in (4, 8) else 0.
        if kind <= 2:
            end = rng.choice((-1, 1))*rng.randint(64, 208)/8
            z = height + rng.randint(-12, 32)/8
            pts.append((end, 0., z))
            if rng.choice((True, False)):
                pts.append((end, rng.choice((-1, 1))*rng.randint(64, 192)/8, z))
        if kind >= 9:
            pts.extend([(rng.randint(1, 15)/16, 0., height+12.),
                        (rng.randint(1, 15)/16, rng.randint(-12, 12)/16, height+24.)])
        length = fsum(dist(p, q) for p, q in zip(pts, pts[1:]))
        if kind == 9:
            length = pts[-1][2]
        if kind == 10:
            length = arc_length(pts)
        section = 4*x*y*(.75 if kind == 1 else 1.)
        perimeter = 4*(x+y)*(1.5 if kind == 1 else 1.)
        factor = (1+scale)/2 if kind == 6 else (1+scale+scale*scale)/3
        expected = section*length*factor
        area = 2*section+perimeter*length if kind <= 1 else None
        runs = len(pts)-1 if kind <= 2 else runs_between_breaks(pts) if kind == 9 else 1
        n = 8 if kind == 1 else 4
        incidence = (n*(runs+1), n*(2*runs+1), n*runs+2)
        row = [kind, len(pts), x, y, scale, twist, *(c for p in pts for c in p)]
        yield kind, ' '.join(map(str, row)), expected, area, incidence


def measure(program, text):
    run = subprocess.run([program, '--point-trial'], input=text, capture_output=True,
                         text=True, timeout=600)
    output = run.stdout.splitlines()
    if run.returncode or len(output) != text.count('\n'):
        raise RuntimeError((program, run.returncode, run.stderr[-600:], output[-1:]))
    if output[0].split()[1:] != output[1].split()[1:]:
        raise RuntimeError('warmup mismatch')
    ns = next(s.split()[1] for s in run.stderr.splitlines() if s.startswith('point_ns '))
    return output[1:], int(ns)


def run(args):
    data = list(cases(args.count, args.family))
    if args.inputs:
        args.inputs.write_text(''.join(f'{i} {r[1]}\n' for i, r in enumerate(data, 1)))
    programs = {'cpp': args.local}
    if args.reference != '-':
        programs['rust'] = args.reference
    totals = {k: [0]*args.runs for k in programs}

    def batch(rows):
        text = ''.join(f'{i} {r[1]}\n' for i, r in enumerate([rows[0], *rows]))
        results = {}
        times = {k: [] for k in programs}
        for i in range(args.runs):
            for key in list(programs)[::(-1)**i]:
                lines, ns = measure(programs[key], text)
                if results.setdefault(key, lines) != lines:
                    raise RuntimeError(('unstable result', key))
                times[key].append(ns)
        return rows, results, times

    failures, counts, witnesses, metrics = Counter(), Counter(), [], {}
    with ThreadPoolExecutor(args.jobs) as pool:
        batches = [data[i:i+32] for i in range(0, len(data), 32)]
        for rows, results, times in pool.map(batch, batches):
            for k in programs:
                totals[k] = [a+b for a, b in zip(totals[k], times[k])]
            for i, (kind, row, volume, area, incidence) in enumerate(rows):
                name = NAMES[kind]
                counts[name] += 1
                peak = metrics.setdefault(name, {})
                pair = []
                for k in programs:
                    result = results[k][i].split()
                    if int(result[0]) != i+1:
                        raise RuntimeError('unordered results')
                    issue = None
                    if len(result) != 9:
                        issue = result[1]
                    else:
                        actual = list(map(float, result[4:]))
                        pair.append(actual)
                        dv = abs(actual[1]/volume-1)
                        peak[k+'_relative_volume'] = max(peak.get(k+'_relative_volume', 0), dv)
                        if tuple(map(int, result[1:4])) != incidence:
                            issue = 'incidence'
                        if not all(map(isfinite, actual)) or dv > (2e-5 if kind == 10 else 1e-8):
                            issue = 'volume'
                        if area and abs(actual[0]/area-1) > 1e-9:
                            issue = 'area'
                    if issue:
                        failures[f'{name}/{k}/{issue}'] += 1
                        if len(witnesses) < 12:
                            witnesses.append([row, k, issue, result])
                if len(pair) == 2:
                    diff = errors(*pair)
                    peak['pair'] = list(map(max, peak.get('pair', [0.]*3), diff))
                    if max(diff) > (1e-4 if kind == 10 else 1e-8):
                        failures[name+'/pair'] += 1
                        if len(witnesses) < 12:
                            witnesses.append([row, 'pair', diff, pair])
    report = dict(seed=SEED, operations=len(data), counts=counts, failures=failures,
                  maximum_error=metrics, pair_metrics=['relative_area', 'relative_volume',
                  'absolute_centroid'], witnesses=witnesses)
    if args.runs > 1:
        report['timings_ms'] = {k: [x/1e6 for x in v] for k, v in totals.items()}
        report['medians_ms'] = {k: statistics.median(v)/1e6 for k, v in totals.items()}
    args.output.write_text(json.dumps(report, indent=2, allow_nan=False)+'\n')
    print(args.count, failures, report.get('medians_ms'))
    if failures:
        raise SystemExit(1)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('reference')
    parser.add_argument('local')
    parser.add_argument('output', type=Path)
    parser.add_argument('--inputs', type=Path)
    parser.add_argument('--count', type=int, default=352)
    parser.add_argument('--family', choices=NAMES)
    parser.add_argument('--runs', type=int, default=1)
    parser.add_argument('--jobs', type=int, default=1)
    args = parser.parse_args()
    if min(args.count, args.runs, args.jobs) < 1 or (args.runs > 1 and args.jobs > 1):
        parser.error('use positive counts and a single worker when timing')
    run(args)
