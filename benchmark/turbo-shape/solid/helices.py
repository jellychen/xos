"""Compare native screw solids against section integrals, without tessellating the oracle."""

import argparse
from collections import Counter
from concurrent.futures import ThreadPoolExecutor
import json
from math import cos, hypot, isfinite, pi, sin, tau
from pathlib import Path
import random
import statistics
import subprocess
import sys


SEED = 443191
NAMES = ('square', 'triangle', 'circle', 'hole', 'joined', 'offset', 'law', 'step')
# Gauss-Legendre on [0,1]. Subdivide the angular integral at least once per half turn.
QUAD = tuple(((1+sign*x)/2, w/2) for sign in (-1, 1) for x, w in (
    (.9602898564975363, .1012285362903763), (.7966664774136267, .2223810344533745),
    (.5255324099163290, .3137066458778873), (.1834346424956498, .3626837833783620)))


def moments(rings, center, radius):
    """Integrals of 1, r, r², z and rz over the original meridian and edge quadrature."""
    edges = []
    if not rings:
        for i in range(4):
            for t, weight in QUAD:
                angle = .5*pi*(i+t)
                edges.append((center+radius*cos(angle), -radius*sin(angle), radius*cos(angle),
                              weight*.5*pi))
        area = pi*radius**2
        return (area, area*center, area*(center**2+radius**2/4), 0., 0.), edges

    area = radial = square = axial = product = 0.
    for ring in rings:
        for (x, y), (u, v) in zip(ring, ring[1:]+ring[:1]):
            # Exterior is clockwise in (radius, height), positive about world Y.
            cross = y*u-x*v
            area += cross/2
            radial += cross*(x+u)/6
            square += cross*(x*x+x*u+u*u)/12
            axial += cross*(y+v)/6
            product += cross*(2*x*y+x*v+y*u+2*u*v)/24
            edges.extend((x+(u-x)*t, u-x, v-y, w) for t, w in QUAD)
    return (area, radial, square, axial, product), edges


def ideal(rings, center, radius, pitch, turns, law):
    """Integrate the exact screw map with Jacobian r+offset over the drawn section."""
    (a, r, rr, z, rz), edges = moments(rings, center, radius)
    area = 2*a
    mass = x = y = height = 0.
    rise = pitch/tau
    law = law or [(0., 0.), (turns, 0.)]
    for (lo, start), (hi, end) in zip(law, law[1:]):
        width = tau*(hi-lo)
        slope = (end-start)/width
        count = int(2*(hi-lo))+1
        for i in range(count):
            for t, w in QUAD:
                f = (i+t)/count
                angle = lo*tau + f*width
                d = start+(end-start)*f
                weight = width*w/count
                radial = r+a*d
                second = rr+2*r*d+a*d*d
                mass += weight*radial
                x += weight*second*cos(angle)
                y += weight*second*sin(angle)
                height += weight*(rz+z*d+radial*rise*angle)
        # The wall area density depends on the angle only through radial offset.
        for t, w in QUAD if slope else ((0., 1.),):
            d = start+(end-start)*t
            area += w*width*sum(s*hypot((p+d)*dr, (p+d)*dz, rise*dr-slope*dz)
                                for p, dr, dz, s in edges)
    return area, mass, x/mass, y/mass, height/mass


def topology(name, turns, law, upstream):
    """Count section copies, trajectory edges and walls from generator and seam rules."""
    generators = {'step': 6, 'circle': 4, 'hole': 8, 'triangle': 3}.get(name, 4)
    seams = {a for a, _ in law if 0 < a < turns}
    half = .5
    while name not in ('triangle', 'circle') and half < turns-.0625:
        if all(abs(half-a) >= .0625 for a, _ in law):
            seams.add(half)
        half += .5
    pieces = len(seams)+1
    if name == 'joined' and not upstream:
        pieces = 1
    # In joined mode only the two axial generators keep their half-turn seams upstream.
    walls = 2*pieces+2 if name == 'joined' and upstream else generators*pieces
    vertices = generators*(pieces+1)
    return vertices, vertices+walls, walls+2


def cases(count, family):
    rng = random.Random(SEED)
    for index in range(count):
        name = family or NAMES[index % len(NAMES)]
        center = rng.randrange(24, 120)/8
        radius = rng.randrange(4, 17)/16
        width = radius if name == 'circle' else rng.randrange(4, 22)/16
        pitch = (2*radius+rng.randrange(1, 40)/16)*rng.choice((-1, 1))
        turns = rng.randrange(2, 49)/16
        tolerance = rng.choice((.00005, .0001, .0002))
        lo, hi = center-width, center+width
        a, b = -radius, radius
        rings = [[(lo, a), (lo, b), (hi, b), (hi, a)]]
        law = []
        if name == 'triangle':
            rings = [[(lo, a), (center, b), (hi, a)]]
        elif name == 'circle':
            rings = []
        elif name == 'step':
            rings = [[(lo, a), (lo, b), (center, b), (center, 0.), (hi, 0.), (hi, a)]]
        elif name == 'hole':
            l, h = center-.5*width, center+.5*width
            rings.append([(l, a/2), (h, a/2), (h, b/2), (l, b/2)])
        elif name == 'offset':
            law = [(0., -.25), (turns, .375)]
        elif name == 'law':
            law = [(0., .125), (turns*.375, -.375), (turns, .25)]
        fields = [pitch, turns, tolerance, int(name=='joined'), len(law)]
        for knot in law:
            fields.extend(knot)
        fields.append(len(rings))
        if not rings:
            fields.extend((center, 0., radius))
        for ring in rings:
            fields.append(len(ring))
            for point in ring:
                fields.extend(point)
        counts = {key: topology(name, turns, law, key == 'rust') for key in ('cpp', 'rust')}
        expected = ideal(rings, center, radius, pitch, turns, law)
        yield name, ' '.join(map(str, fields)), expected, tolerance, counts


def measure(program, text):
    result = subprocess.run([program, '--helix-trial'], input=text, text=True,
                            capture_output=True, timeout=300)
    lines = result.stdout.splitlines()
    if result.returncode or len(lines) != text.count('\n'):
        raise RuntimeError((program, len(lines), result.stderr[-400:]))
    if lines[0].split()[1:] != lines[1].split()[1:]:
        raise RuntimeError('unstable warmup')
    ns = next(s.split()[1] for s in result.stderr.splitlines() if s.startswith('helix_ns '))
    return lines[1:], int(ns)


def errors(actual, ref):
    return [abs(actual[0]/ref[0]-1), abs(actual[1]/ref[1]-1),
            max(abs(x-y) for x, y in zip(actual[2:], ref[2:]))]


def run(args):
    programs = {'cpp': args.local}
    if args.reference != '-':
        programs['rust'] = args.reference
    totals = {key: [0]*args.runs for key in programs}
    failures, different, counts = Counter(), Counter(), Counter()
    witnesses = []
    peak = {key: [0., 0., 0.] for key in programs}
    paired = [0., 0., 0.]
    source = list(cases(args.count, args.family))
    if args.inputs:
        args.inputs.write_text(''.join(f'{i} {row[1]}\n' for i, row in enumerate(source, 1)))

    def batch(data):
        text = ''.join(f'{i} {row[1]}\n' for i, row in enumerate([data[0], *data]))
        results = {}
        times = {key: [] for key in programs}
        for i in range(args.runs):
            for key in list(programs)[::(-1)**i]:
                lines, ns = measure(programs[key], text)
                if results.setdefault(key, lines) != lines:
                    raise RuntimeError(('unstable', key))
                times[key].append(ns)
        return data, results, times

    with ThreadPoolExecutor(max_workers=args.jobs) as pool:
        for data, results, times in pool.map(batch, (source[i:i+32] for i in range(0, len(source), 32))):
            processed = sum(counts.values())
            if processed and processed % 4096 == 0:
                print(processed, file=sys.stderr, flush=True)
            for key in programs:
                totals[key] = [a+b for a, b in zip(totals[key], times[key])]
            for i, (name, text, expected, tolerance, counts_by_kernel) in enumerate(data):
                counts[name] += 1
                matched, elements = [], []
                for key in programs:
                    row = results[key][i].split()
                    if int(row[0]) != i+1:
                        raise RuntimeError('out of order')
                    issue = None
                    if len(row) != 9:
                        issue = row[1]
                    else:
                        elements.append(tuple(map(int, row[1:4])))
                        if elements[-1] != counts_by_kernel[key]:
                            issue = 'topology'
                        got = list(map(float, row[4:]))
                        matched.append(got)
                        error = errors(got, expected)
                        peak[key] = list(map(max, peak[key], error))
                        if not all(map(isfinite, got)) or error[0] > tolerance or error[1] > 1e-8 or error[2] > 2*tolerance:
                            issue = 'moments'
                    if issue:
                        failures[f'{key}/{name}/{issue}'] += 1
                        if len(witnesses) < 10:
                            witnesses.append([key, text, expected, row])
                if len(set(elements)) > 1:
                    different[name] += 1
                if len(matched) == 2:
                    delta = errors(*matched)
                    paired = list(map(max, paired, delta))
                    if max(delta) > 1e-8:
                        failures[f'pair/{name}/moments'] += 1
                        if len(witnesses) < 10:
                            witnesses.append(['pair', text, *matched])
    report = dict(seed=SEED, operations=args.count, families=counts, failures=failures,
                  expected_counts_checked=True,
                  topology_count_differences=different, maximum_error=peak,
                  metrics=['relative_area', 'relative_volume', 'absolute_centroid'], witnesses=witnesses)
    if len(programs) == 2:
        report['maximum_pair_difference'] = paired
    if args.runs > 1 and not failures and not different:
        report['timings_ms'] = {key: [v/1e6 for v in values] for key, values in totals.items()}
        report['medians_ms'] = {key: statistics.median(v) for key, v in report['timings_ms'].items()}
    return report


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('reference')
    parser.add_argument('local')
    parser.add_argument('output', type=Path)
    parser.add_argument('--inputs', type=Path)
    parser.add_argument('--count', type=int, default=1024)
    parser.add_argument('--runs', type=int, default=1)
    parser.add_argument('--jobs', type=int, default=1)
    parser.add_argument('--family', choices=NAMES)
    args = parser.parse_args()
    if min(args.count, args.runs, args.jobs) < 1 or (args.runs > 1 and args.jobs > 1):
        parser.error('positive counts and single-worker timings required')
    report = run(args)
    args.output.write_text(json.dumps(report, allow_nan=False, indent=2)+'\n')
    print(json.dumps(report['failures']))
    if report['failures']:
        raise SystemExit(1)
