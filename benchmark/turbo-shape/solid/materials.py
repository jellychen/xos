"""Verify planar unions, lower cap edges and reflections against independent unit cells."""

import argparse
from collections import Counter
from concurrent.futures import ThreadPoolExecutor
from functools import lru_cache
from itertools import chain, islice
import json
from math import isfinite
from pathlib import Path
import random
import statistics
import subprocess
import sys


SEED = 803149
NAMES = ('overlap', 'bridge', 'cross', 'annulus', 'islands', 'split_hole', 'fill',
         'coincident', 'apart', 'skew', 'asymmetric', 'touch', 'random', 'random_mirror')


def layout(name, rng):
    """Each rectangle is half open on the upper side. A tuple of boxes removes holes."""
    if name in ('tiles', 'separate'):
        step = 1 if name == 'tiles' else 3
        return [((x, y, x+1, y+1),) for x in range(-16*step+(step-1)//2, 16*step, step)
                for y in range(-16*step+(step-1)//2, 16*step, step)]
    box = (-6, -6, 6, 6)
    hole = (-4, -4, 4, 4)
    if name == 'overlap':
        return [((-6, -3, 2, 3),), ((-1, -3, 6, 3),)]
    if name in ('bridge', 'touch'):
        pair = [((-6, -4, 0, 0),), ((0, 0, 6, 4),)]
        return pair if name == 'touch' else pair + [((-2, -2, 2, 2),)]
    if name == 'cross':
        return [((-6, -1, 6, 1),), ((-1, -6, 1, 6),)]
    if name == 'annulus':
        return [(box, hole), ((-6, -1, 6, 1),), ((-1, -6, 1, 6),)]
    if name == 'islands':
        return [(box, hole), ((-3, -3, 3, 3), (-2, -2, 2, 2)), ((-1, -1, 1, 1),)]
    if name == 'split_hole':
        return [(box, hole), ((-1, -4, 1, 4),)]
    if name == 'fill':
        return [(box, hole), (hole,), ((-3, -3, 3, 3),)]
    if name == 'coincident':
        return [(box, hole), (box, hole), (box, hole)]
    if name == 'apart':
        return [((-6, -3, -3, 3),), ((3, -3, 6, 3),), ((-1, -2, 1, 2),)]
    if name == 'skew':
        return [((-5, -3, 2, 1),), ((-2, -1, 5, 3),)]
    if name == 'asymmetric':
        # Equal missing areas on opposite corners keep the center on both axes.
        return [(box, (-5, -4, -3, -1), (3, 1, 5, 4))]
    result = []
    for _ in range(rng.randrange(2, 9)):
        a, c = sorted(rng.sample(range(-6, 7), 2))
        b, d = sorted(rng.sample(range(-6, 7), 2))
        result.append(((a, b, c, d),))
        if name == 'random_mirror':
            result.append(((-c, b, -a, d),))
    return result


@lru_cache(maxsize=2048)
def cells(bounds):
    a, b, c, d = bounds
    return frozenset((x, y) for x in range(a, c) for y in range(b, d))


@lru_cache(maxsize=256)
def oracle(source, axis):
    """A unit edge is exposed iff its neighboring unit cell is missing."""
    filled = set()
    for outer, *holes in source:
        filled.update(cells(outer).difference(*map(cells, holes)))
    arcs = set()
    for x, y in filled:
        if (x-1, y) not in filled:
            arcs.add((x, y, 1))
        if (x+1, y) not in filled:
            arcs.add((x+1, y, 1))
        if (x, y-1) not in filled:
            arcs.add((x, y, 0))
        if (x, y+1) not in filled:
            arcs.add((x, y+1, 0))
    incidence = Counter()
    for x, y, v in arcs:
        incidence[x, y] += 1
        incidence[x+1-v, y+v] += 1
    if any(v != 2 for v in incidence.values()):
        return None
    if axis == 0:
        image = {(-1-x, y) for x, y in filled}
    elif axis == 1:
        image = {(x, -1-y) for x, y in filled}
    elif axis == 2:
        image = {(y, x) for x, y in filled}
    else:
        image = filled
    center = tuple(sum(p[k]+.5 for p in filled)/len(filled) for k in (0, 1))
    return len(filled), sum(e[2] for e in arcs), center, arcs, int(filled == image)


def cases(count, family):
    rng = random.Random(SEED)
    for i in range(count):
        name = family or NAMES[i % len(NAMES)]
        shapes = layout(name, rng)
        axis = 0 if name in ('random_mirror', 'asymmetric', 'skew') else rng.randrange(4)
        sx = rng.randrange(12, 81)/16
        sy = sx if axis == 2 else rng.randrange(12, 81)/16
        low = rng.randrange(-96, 40)/16
        high = low+rng.randrange(8, 150)/16
        normal = ((1, 0, 0), (0, 1, 0), (1, -1, 0), (0, 0, 1))[axis]
        # Rotate every third layout with an exact dyadic 3-4-5 basis.
        # The oracle stays on the unrotated lattice for independent checks.
        rotated = i % 3 == 1 and name in NAMES
        if rotated:
            sx, sy = 5*sx/4, 5*sy/4
            nx, ny, nz = normal
            normal = (3*nx-4*ny, 4*nx+3*ny, 5*nz)

        def place(x, y):
            return ((3*x-4*y)/5, (4*x+3*y)/5) if rotated else (x, y)

        truth = oracle(tuple(shapes), axis)
        rng.shuffle(shapes)
        row = [low, high, 0, 0, (low+high)/2, *normal, len(shapes)]
        for shape in shapes:
            row.append(len(shape))
            for j, (a, b, c, d) in enumerate(shape):
                ring = [(a*sx, b*sy), (c*sx, b*sy), (c*sx, d*sy), (a*sx, d*sy)]
                ring = [place(*p) for p in ring]
                if j:
                    ring.reverse()
                first = rng.randrange(4)
                row.extend((4, *chain.from_iterable(ring[first:]+ring[:first])))
        expected = None
        if truth:
            units, vertical, (x, y), arcs, same = truth
            surface = units*sx*sy
            length = vertical*sy+(len(arcs)-vertical)*sx
            mass = [2*surface+length*(high-low), surface*(high-low), *place(x*sx, y*sy), (low+high)/2]
            expected = (mass, same, arcs, sx, sy, rotated)
        yield name, ' '.join(map(str, row)), expected


def expand(values, sx, sy, rotated):
    """Split output edges at lattice stations, rejecting extra or duplicated boundaries."""
    result = set()
    if len(values) % 4:
        return None
    for i in range(0, len(values), 4):
        a, b, c, d = values[i:i+4]
        if rotated:
            a, b, c, d = (3*a+4*b)/5, (3*b-4*a)/5, (3*c+4*d)/5, (3*d-4*c)/5
        coords = [a/sx, b/sy, c/sx, d/sy]
        if any(not isfinite(x) or abs(x-round(x)) > 1e-8 or abs(x) > 50 for x in coords):
            return None
        a, b, c, d = map(round, coords)
        if (a == c) == (b == d):
            return None
        v = int(a == c)
        for k in range(abs(c-a)+abs(d-b)):
            edge = (min(a, c)+k*(1-v), min(b, d)+k*v, v)
            if edge in result:
                return None
            result.add(edge)
    return result


def execute(program, stream):
    p = subprocess.run([program, '--material-trial'], input=stream, text=True, timeout=300,
                       capture_output=True)
    rows = p.stdout.splitlines()
    if p.returncode or len(rows) != stream.count('\n'):
        raise RuntimeError((program, len(rows), p.stderr[-1000:]))
    if rows[0].split()[1:] != rows[1].split()[1:]:
        raise RuntimeError('unstable warmup')
    times = [int(next(s.split()[1] for s in p.stderr.splitlines() if s.startswith(key+'_ns ')))
             for key in ('material', 'mirror')]
    return rows[1:], times


def run(args):
    programs = {'cpp': args.local}
    if args.reference != '-':
        programs['baseline' if args.baseline else 'rust'] = args.reference
    totals = {k: [[0., 0.] for _ in range(args.runs)] for k in programs}
    counts, failed, topology = Counter(), Counter(), Counter()
    checks, witnesses = Counter(), []
    peak = {k: [0.]*3 for k in programs}

    def batch(data):
        stream = ''.join(f'{i} {text}\n' for i, (_, text, _) in enumerate([data[0], *data]))
        lines = {}
        times = {k: [] for k in programs}
        for rep in range(args.runs):
            for k in list(programs)[::(-1)**rep]:
                out, t = execute(programs[k], stream)
                if lines.setdefault(k, out) != out:
                    raise RuntimeError(('unstable', k))
                times[k].append(t)
        return data, lines, times

    def check(result):
        data, lines, times = result
        for key in programs:
            for i, (a, b) in enumerate(times[key]):
                totals[key][i][0] += a/1e6
                totals[key][i][1] += b/1e6
        for i, (name, text, expected) in enumerate(data):
            counts[name] += 1
            checks['touch' if not expected else 'symmetric' if expected[1] else 'different'] += 1
            elements = {}
            for key in programs:
                row = lines[key][i].split()
                if int(row[0]) != i+1:
                    raise RuntimeError('out of order')
                issues = []
                if not expected:
                    if row[1:] != ['refused']:
                        issues.append('contact')
                elif len(row) < 10:
                    issues.append(row[1])
                else:
                    elements[key] = row[1:4]
                    mass, same, boundary, sx, sy, rotated = expected
                    got = list(map(float, row[4:9]))
                    err = [abs(got[0]/mass[0]-1), abs(got[1]/mass[1]-1),
                           max(abs(a-b) for a, b in zip(got[2:], mass[2:]))]
                    if not all(isfinite(x) for x in got) or max(err) >= 1e-8:
                        issues.append('mass')
                    peak[key] = list(map(max, peak[key], err))
                    if int(row[9]) != same:
                        issues.append('unknown' if row[9] == '-1' else 'mirror')
                    if expand(list(map(float, row[10:])), sx, sy, rotated) != boundary:
                        issues.append('edges')
                for issue in issues:
                    failed[f'{key}/{name}/{issue}'] += 1
                    if len(witnesses) < 8:
                        witnesses.append([key, issue, text, lines[key][i]])
            if len(set(map(tuple, elements.values()))) > 1:
                topology[name] += 1

    source = cases(args.count, args.family)
    with ThreadPoolExecutor(max_workers=args.jobs) as pool:
        pending = []
        size = 128 if args.jobs == 1 else 32
        for begin in range(0, args.count, size):
            pending.append(pool.submit(batch, list(islice(source, size))))
            if len(pending) >= args.jobs*2:
                check(pending.pop(0).result())
            if begin and begin % 4096 == 0:
                print(begin, file=sys.stderr, flush=True)
        for job in pending:
            check(job.result())
    report = dict(seed=SEED, operations=args.count, rotated=((args.count+1)//3 if not args.family or args.family in NAMES else 0), families=counts, expected=checks,
                  failures=failed, topology_count_differences=topology, maximum_error=peak,
                  metrics=['relative_area', 'relative_volume', 'absolute_centroid'],
                  witnesses=witnesses)
    if args.runs > 1 and not failed and not topology and not checks['touch']:
        report['timings_ms'] = totals
        report['medians_ms'] = {k: list(map(statistics.median, zip(*v))) for k, v in totals.items()}
    return report


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('reference')
    parser.add_argument('local')
    parser.add_argument('output', type=Path)
    parser.add_argument('--baseline', action='store_true', help='compare two local binaries')
    parser.add_argument('--count', type=int, default=1024)
    parser.add_argument('--jobs', type=int, default=1)
    parser.add_argument('--runs', type=int, default=1)
    parser.add_argument('--family', choices=(*NAMES, 'tiles', 'separate'))
    args = parser.parse_args()
    if min(args.count, args.jobs, args.runs) < 1 or (args.runs > 1 and args.jobs > 1):
        parser.error('positive counts and single-worker timings required')
    report = run(args)
    args.output.write_text(json.dumps(report, indent=2, allow_nan=False)+'\n')
    print(json.dumps(report['failures']))
    if report['failures']:
        raise SystemExit(1)
