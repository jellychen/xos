"""Differential curve reversal, line, displacement and modeling checks against SMLib."""

import argparse
from collections import Counter, defaultdict
from contextlib import ExitStack
import json
import math
from pathlib import Path
import random
import runpy
import struct
import subprocess
import tempfile

FIT = runpy.run_path(str(Path(__file__).with_name('smlib-interpolation.py')))
SIZE = struct.Struct('=I')
HEADER = struct.Struct('=II')


def cases(args):
    rng = random.Random(args.seed)
    for i in range(args.count):
        p = 1+i % 16
        mode = i//16 % 8
        n = p+rng.randrange(3, 15)
        a, b = [(0., 1.), (-3., 3.), (3., 16.), (-12., -.125), (.1, .9), (-.3, 1.),
                (1.25, 3.75), (-1., 0.)][mode]
        inner = sorted(a+(b-a)*rng.uniform(.05, .95) for _ in range(n-p-1))
        label = 'ordinary'
        if args.stress:
            label = ('near_start', 'near_end', 'merged', 'large_sum', 'offset',
                     'negative_sum', 'lost_step', 'tiny')[mode]
            a, b = [(0., 1.), (-1., 0.), (0., 1.), (1.e308, 1.1e308),
                    (1.e12, 1.e12+.25), (-1.1e308, -1.e308), (0., 1.), (0., 1.e-26)][mode]
            inner = [a+(b-a)*(j+1)/(n-p) for j in range(n-p-1)]
            if mode == 0:
                inner[0] = math.nextafter(a, b)
            elif mode == 1:
                inner[-1] = math.nextafter(b, a)
            elif mode == 2:
                inner[:2] = [.01, math.nextafter(.01, 1.)]
            elif mode == 6:
                inner[0] = 1.5e-16
        elif mode == 5:
            label = 'unclamped'
        elif mode == 6:
            label = 'multiple'
            inner[:min(p+1, len(inner))] = [inner[0]]*min(p+1, len(inner))
        knots = [a]*(p+1)+inner+[b]*(p+1)
        if label == 'unclamped':
            knots[:p] = [a-1.]*p
            knots[-p:] = [b+.75]*p
        poles = []
        for j in range(n):
            w = 1. if i//9 % 3 == 0 else rng.uniform(.25, 4.)
            poles.append((j*w, w*rng.uniform(-1., 1.), w*rng.uniform(-2., 2.), w))
        x = [rng.uniform(-1.e4, 1.e4) for _ in range(3)]
        y = [rng.uniform(-1.e4, 1.e4) for _ in range(3)]
        if i % 5 == 0:
            y = x
        elif i % 5 == 1:
            y = [0., -0., 0.]
        elif i % 5 == 2:
            y = [math.nextafter(x[0], math.inf), *x[1:]]
        elif i % 5 == 3:
            x = [0., -0., 0.]
        yield label, p, knots, poles, x, y


def generate(path, args):
    with path.open('wb') as stream:
        for _, p, knots, poles, x, y in cases(args):
            stream.write(HEADER.pack(p, len(poles)))
            stream.write(FIT['pack'](knots+[v for pt in poles for v in pt]+x+y))


def record(stream):
    values = []
    for _ in range(5):
        size, = SIZE.unpack(stream.read(SIZE.size))
        data = stream.read(8*size)
        if len(data) != 8*size:
            raise ValueError('truncated orientation record')
        values.append(data)
    return values


def position(knots, p, poles, t):
    row = FIT['coefficients'](knots, p, len(poles), t)
    h = [math.fsum(w*poles[j][d] for j, w in row) for d in range(4)]
    return [x/h[3] for x in h[:3]]


def check(case, actual, oracle, checked, previous, stats):
    label, p, knots, poles, x, y = case
    stats['calls'] += 1
    if previous:
        for name, a, b in zip(('curve', 'knots', 'weights', 'line', 'vector'), previous, oracle):
            stats['old_'+name] += a != b
    if actual[1:] != oracle[1:]:
        raise ValueError('unexpected raw line or metadata')
    if checked[1:3] != oracle[1:3] or checked[4] != oracle[4] or checked[3] != (b'' if x == y else oracle[3]):
        raise ValueError('incorrect line admission or metadata')
    stats['coincident'] += x == y
    for result, end in ((actual[3], y), (actual[4], [a+b for a, b in zip(x, y)])):
        if result != FIT['pack']([4., 0., 0., 1., 1., *x, 1., *end, 1.]):
            raise ValueError('invalid unit-domain line')
    raw = struct.unpack(f'={len(knots)}d', oracle[1])
    weights = [pt[3] for pt in reversed(poles)]
    if (oracle[2] != FIT['pack'](weights) or
            oracle[0] != FIT['pack']([float(len(raw)), *raw, *(v for pt in reversed(poles) for v in pt)])):
        raise ValueError('in-place and separate SMLib reversal disagree')
    if raw[0] != knots[0] or raw[-1] != knots[-1]:
        raise ValueError('outer knots changed')
    invalid = (not all(map(math.isfinite, raw)) or raw[p] >= raw[len(poles)] or
               max(Counter(raw).values()) > p+1 or any(a > b for a, b in zip(raw, raw[1:])))
    if actual[0] != (b'' if invalid else oracle[0]):
        raise ValueError('unexpected curve difference')
    stats['invalid_basis'] += invalid
    if invalid:
        if checked[0]:
            raise ValueError('invalid curve accepted')
        return 0.
    collapsed = len(set(raw)) != len(set(knots))
    stats['collapsed'] += collapsed
    def supported(u):
        return (u[p+1] >= u[p]+1.e-12 and
                u[len(poles)] >= u[len(poles)-1]+1.e-12)
    expected = not collapsed and supported(knots) and supported(raw)
    if checked[0] != (oracle[0] if expected else b''):
        raise ValueError('unsafe or altered reversal')
    stats['accepted'] += bool(checked[0])
    if not checked[0] and not collapsed:
        stats['additional_refusal'] += 1
    if collapsed:
        return 0.
    # Compare at the same fraction of each original and reversed knot span.
    # Compute the local basis after translating knots to the span start to
    # avoid cancellation when generating a station at a large origin.
    intervals = [j for j in range(p, len(poles)) if knots[j] < knots[j+1]]
    worst = 0.
    for j in sorted({intervals[0], intervals[len(intervals)//2], intervals[-1]}):
        k = len(knots)-2-j
        u = [v-knots[j] for v in knots]
        v = [w-raw[k] for w in raw]
        a = position(u, p, poles, .375*u[j+1])
        b = position(v, p, poles[::-1], .625*v[k+1])
        error = math.dist(a, b)/max(1., math.hypot(*a))
        if not math.isfinite(error):
            raise ValueError('nonfinite shape error')
        worst = max(worst, error)
        stats['stations'] += 1
    stats['shape_failed'] += worst > 1.e-10
    stats['accepted_issue'] += bool(checked[0]) and worst > 1.e-10
    return worst


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('native', 'reference', 'report'):
        parser.add_argument(name, type=Path)
    parser.add_argument('--before', type=Path)
    parser.add_argument('--count', type=int, default=16384)
    parser.add_argument('--seed', type=int, default=61781)
    parser.add_argument('--stress', action='store_true')
    args = parser.parse_args()
    if args.count < 1:
        parser.error('positive curve count required')
    with tempfile.TemporaryDirectory() as root, ExitStack() as stack:
        source = Path(root)/'source'
        generate(source, args)
        digest = FIT['digest']
        report = dict(reference=FIT['REFERENCE'], seed=args.seed, count=args.count, stress=args.stress,
                      input_sha256=digest(source))
        streams = []
        for key, binary in [('raw', args.native), ('native', args.native), ('reference', args.reference),
                            ('checked', args.native), ('before', args.before)]:
            if binary:
                output = Path(root)/key
                mode = 'orientation-'+key if key in ('raw', 'checked') else 'orientation'
                subprocess.check_call([binary, source, output, mode], timeout=120)
                report[key+'_sha256'] = digest(output)
                if key != 'raw':
                    streams.append(stack.enter_context(output.open('rb')))
        if report['raw_sha256'] != report['reference_sha256']:
            raise ValueError('raw curve data differs from the SMLib oracle')
        groups = defaultdict(Counter)
        worst = {}
        for i, case in enumerate(cases(args)):
            values = [record(stream) for stream in streams]
            label = case[0]
            error = check(case, *values[:3], values[3] if args.before else None, groups[label])
            if label not in worst or error > worst[label]['error']:
                worst[label] = dict(index=i, error=error)
        if any(stream.read(1) for stream in streams):
            raise ValueError('trailing data')
        report.update(groups=groups, worst=worst)
        args.report.write_text(json.dumps(report, indent=2, allow_nan=False)+'\n')
        totals = sum(groups.values(), Counter())
        print(totals, worst)
        if (totals['shape_failed'] or totals['invalid_basis'] or totals['collapsed'] or totals['additional_refusal'] or
                report['native_sha256'] != report['reference_sha256']):
            raise SystemExit(1)


if __name__ == '__main__':
    main()
