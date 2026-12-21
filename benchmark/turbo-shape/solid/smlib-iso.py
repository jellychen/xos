"""Compare every section knot, homogeneous control, and rejection on both tensor axes."""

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


def axis(rng, p, repetitions, unclamped):
    lo, hi = rng.choice([(0., 1.), (-2., 3.), (125., 125.25)])
    length = hi-lo
    inner = lo+length*rng.uniform(.3, .7)
    knots = ([lo]*(p+1)+[lo+.125*length]+[inner]*repetitions+
             [lo+.875*length]+[hi]*(p+1))
    if unclamped:
        knots[:p] = [lo-length]*p
        knots[-p:] = [hi+length]*p
    stations = [lo, hi, inner, math.nextafter(inner, lo), math.nextafter(inner, hi),
                lo+length*rng.random(), lo+.125*length, lo+.875*length]
    return p, knots, len(knots)-p-1, stations, unclamped


def cases(seed, count):
    rng = random.Random(seed)
    for i in range(count):
        p, q = 1+i % 16, 1+(i//16) % 16
        axes = [axis(rng, d, (1, d, d+1, 1+rng.randrange(d))[((i//256)+j) % 4],
                     d > 1 and i % 19 == j) for j, d in enumerate((p, q))]
        net = []
        for y in range(axes[1][2]):
            for x in range(axes[0][2]):
                w = 1. if i % 3 == 0 else rng.uniform(.25, 4.)
                net.append((x*w, y*w, rng.uniform(-1., 1.)*w, w))
        yield axes, net


def generate(path, seed, count):
    with path.open('w') as stream:
        for axes, net in cases(seed, count):
            a, b = axes
            print(a[2], b[2], a[0], b[0], len(a[3]), len(b[3]), file=stream)
            for axis_data in axes:
                print(*axis_data[1], file=stream)
            for point in net:
                print(*point, file=stream)
            for axis_data in axes:
                print(*axis_data[3], file=stream)


def read(stream, free):
    flag = stream.read(1)
    if flag == bytes(1):
        return None
    if flag != bytes([1]):
        raise ValueError('missing section status')
    _, knots, size, _, _ = free
    if stream.read(len(knots)*8) != FIT['pack'](knots):
        raise ValueError('changed free knots')
    data = stream.read(size*32)
    if len(data) != size*32:
        raise ValueError('truncated control polygon')
    return data


def check_shape(axis_data, net, t, fixed, width, data):
    p, knots, size, _, unclamped = axis_data
    if unclamped and t == knots[size]:
        # At the active right end of an unclamped basis use the polynomial limit.
        coeffs = [(size-1, 1.)]
        for level in range(1, p+1):
            result = defaultdict(float)
            for j, value in coeffs:
                span = knots[j+level]-knots[j]
                if span:
                    result[j] += value*(t-knots[j])/span
                    result[j-1] += value*(knots[j+level]-t)/span
            coeffs = list(result.items())
    else:
        coeffs = FIT['coefficients'](knots, p, size, t)
    error = 0.
    for k, pole in enumerate(FIT['POINT'].iter_unpack(data)):
        if not all(map(math.isfinite, pole)) or pole[3] <= 0.:
            raise ValueError('invalid control')
        for d, x in enumerate(pole):
            y = math.fsum(f*net[j*width+k if fixed else k*width+j][d] for j, f in coeffs)
            error = max(error, abs(x-y)/max(1., abs(y)))
    return error


def compare(args, native, reference, before, checked):
    groups = defaultdict(Counter)
    worst = {}
    for axes, net in cases(args.seed, args.count):
        for fixed, axis_data in enumerate(axes):
            p, knots, size, stations, unclamped = axis_data
            free = axes[1-fixed]
            for index, t in enumerate(stations):
                boundary = index < 2
                name = ('v' if fixed else 'u') + ('_unclamped' if boundary and unclamped else
                                                  '_boundary' if boundary else '_interior')
                stats = groups[name]
                stats['calls'] += 1
                a, b = read(native, free), read(reference, free)
                if before:
                    old = read(before, free)
                    stats['old_different'] += old != b
                    stats['old_status'] += (old is None) != (b is None)
                if a != b or (a is None) != (not boundary and knots.count(t) > p):
                    raise ValueError(f'wrong section in {name} at {stats["calls"]}')
                accepted = read(checked, free)
                if accepted != (None if boundary and unclamped else a):
                    raise ValueError('unexpected section admission')
                stats['accepted'] += accepted is not None
                if a is None:
                    stats['rejected'] += 1
                    continue
                error = check_shape(axis_data, net, t, fixed, axes[0][2], a)
                stats['controls'] += free[2]
                stats['shape_failed'] += error > 1.e-10
                worst[name] = max(error, worst.get(name, 0.))
    for stream in (native, reference, before, checked):
        if stream and stream.read(1):
            raise ValueError('trailing records')
    return groups, worst


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('native', 'reference', 'report'):
        parser.add_argument(name, type=Path)
    parser.add_argument('--before', type=Path)
    parser.add_argument('--count', type=int, default=2048)
    parser.add_argument('--seed', type=int, default=18329)
    args = parser.parse_args()
    if args.count < 1:
        parser.error('positive surface count required')
    with tempfile.TemporaryDirectory() as root:
        source = Path(root)/'surfaces'
        generate(source, args.seed, args.count)
        digest = FIT['digest']
        report = dict(reference=FIT['REFERENCE'], input_sha256=digest(source), seed=args.seed, count=args.count)
        for key in ('native', 'reference', 'before'):
            binary = getattr(args, key)
            if binary:
                path = Path(root)/key
                subprocess.check_call([binary, source, path, '1', 'iso'], timeout=90)
                report[key+'_sha256'] = digest(path)
        checked = Path(root)/'checked'
        subprocess.check_call([args.native, source, checked, '1', 'iso-checked'], timeout=90)
        report['checked_sha256'] = digest(checked)
        with ExitStack() as stack:
            def reader(key):
                return stack.enter_context((Path(root)/key).open('rb'))
            groups, worst = compare(args, reader('native'), reader('reference'),
                                    reader('before') if args.before else None, reader('checked'))
        report.update(groups=groups, worst=worst)
        args.report.write_text(json.dumps(report, indent=2, allow_nan=False)+'\n')
        totals = sum(groups.values(), Counter())
        print(totals, worst)
        if totals['shape_failed'] or report['native_sha256'] != report['reference_sha256']:
            raise SystemExit(1)


if __name__ == '__main__':
    main()
