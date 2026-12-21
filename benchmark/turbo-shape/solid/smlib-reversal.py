"""Check both SMLib tensor reversal paths, support rejection and independent geometry."""

import argparse
from collections import Counter, defaultdict
from contextlib import ExitStack
import json
import math
from pathlib import Path
import random
import runpy
import statistics
import struct
import subprocess
import tempfile

HERE = Path(__file__).parent
ISO = runpy.run_path(str(HERE/'smlib-iso.py'))
CURVE = runpy.run_path(str(HERE/'smlib-orientation.py'))
FIT = ISO['FIT']
POINT = struct.Struct('=4d')


def cases(args):
    rng = random.Random(args.seed)
    if args.large:
        for w, h in ((256, 257), (513, 192), (512, 512), (1024, 513)):
            axes = [(3, [0.]*3+[j/(n-3) for j in range(n-2)]+[1.]*3, n) for n in (w, h)]
            yield f'{w}x{h}', axes, [(i % w, i//w, i % 83, 1.) for i in range(w*h)]
        return
    if args.stress:
        for i, (label, p, knots, row, _, _) in enumerate(CURVE['cases'](args)):
            axes = [(p, knots, len(row)), ISO['axis'](rng, 1+i % 4, 1, False)[:3]]
            if i//128 % 2:
                axes.reverse()
            net = []
            for j in range(axes[1][2]):
                for k in range(axes[0][2]):
                    w = rng.uniform(.125, 8.)
                    net.append((k*w, j*w, rng.uniform(-1., 1.)*w, w))
            yield label, axes, net
        return
    for i, (axes, net) in enumerate(ISO['cases'](args.seed, args.count)):
        name = 'unclamped' if any(a[4] for a in axes) else 'ordinary'
        if name == 'ordinary' and i % 7 == 0:
            # Both poles and weights agree along the periodic seam.
            w, h = axes[0][2], axes[1][2]
            if i % 2:
                net[-w:] = net[:w]
            else:
                net[w-1::w] = net[::w]
            name = 'closed'
        yield name, [a[:3] for a in axes], net


def generate(path, args):
    with path.open('w') as stream:
        for _, (u, v), net in cases(args):
            print(u[2], v[2], u[0], v[0], 1, 1, file=stream)
            print(*u[1], *v[1], file=stream)
            for point in net:
                print(*point, file=stream)
            print(0, 0, file=stream)


def supported(axis):
    degree, knots, count = axis
    return (knots[degree+1] >= knots[degree]+1.e-12 and
            knots[count] >= knots[count-1]+1.e-12)


def position(axes, net, spans, fractions):
    # Translate before computing the station so a large knot origin cannot round it away.
    coeffs = []
    for (degree, knots, count), j, fraction in zip(axes, spans, fractions):
        local = [x-knots[j] for x in knots]
        coeffs.append(FIT['coefficients'](local, degree, count, fraction*local[j+1]))
    row = [(u*v, net[i+j*axes[0][2]]) for j, v in coeffs[1] for i, u in coeffs[0]]
    point = [math.fsum(value*p[d] for value, p in row) for d in range(4)]
    return tuple(x/point[3] for x in point[:3])


def shape(axes, net, edited, poles, axis):
    spans = [[i for i in range(p, n) if knots[i] < knots[i+1]] for p, knots, n in axes]
    for sample in (0, 1, 2):
        original = [s[(len(s)-1)*sample//2] for s in spans]
        target = original.copy()
        target[axis] = len(axes[axis][1])-2-original[axis]
        f = [.375, .625]
        a = position(axes, net, original, f)
        f[axis] = 1.-f[axis]
        b = position(edited, poles, target, f)
        error = math.dist(a, b)/max(1., math.hypot(*a))
        if not math.isfinite(error):
            raise ValueError('nonfinite shape residual')
        yield error


def verify(streams, axes, net, axis, stats):
    count = 3+sum(8*(len(a[1])+1) for a in axes)+len(net)*POINT.size
    record = streams['reference'].read(count)
    if len(record) != count or record[:3] != bytes((1, axes[0][0], axes[1][0])):
        raise ValueError('missing tensor or changed degree')
    for name in ('raw', 'in_place'):
        if streams[name].read(count) != record:
            raise ValueError(f'{name} differs from SMLib')
    stats['calls'] += 1
    offset = 3
    edited = []
    for d, (degree, knots, size) in enumerate(axes):
        length, *values = struct.unpack_from(f'={len(knots)+1}d', record, offset)
        if length != len(knots) or (axis != d and values != knots):
            raise ValueError('unexpected knot length or untouched direction')
        edited.append((degree, values, size))
        offset += 8*(len(knots)+1)
    w = axes[0][2]
    expected = (net[i:i+w][::-1] for i in range(0, len(net), w)) if not axis else (
        net[i:i+w] for i in range(len(net)-w, -1, -w))
    if any(FIT['pack']([x for pt in row for x in pt]) !=
           record[offset+i*w*32:offset+(i+1)*w*32] for i, row in enumerate(expected)):
        raise ValueError('wrong pole permutation')
    stats['controls'] += len(net)
    p, raw, n = edited[axis]
    invalid = (not all(map(math.isfinite, raw)) or raw[p] >= raw[n] or
               max(Counter(raw).values()) > p+1 or any(a > b for a, b in zip(raw, raw[1:])))
    collapsed = not invalid and len(set(raw)) != len(set(axes[axis][1]))
    unsafe = not (invalid or collapsed) and not all(map(supported, axes+edited))
    accepted = not (invalid or collapsed or unsafe)
    for name, valid in (('native', not invalid), ('checked', accepted)):
        if streams[name].read(count if valid else 1) != (record if valid else bytes(1)):
            raise ValueError(f'{name} returned unexpected tensor or status')
    stats['invalid_basis'] += invalid
    stats['merged'] += collapsed
    stats['end_support'] += unsafe
    stats['accepted'] += accepted
    if not accepted:
        return 0.
    poles = list(POINT.iter_unpack(record[offset:]))
    errors = list(shape(axes, net, edited, poles, axis))
    stats['samples'] += len(errors)
    stats['shape_failed'] += sum(e > 1.e-10 for e in errors)
    return max(errors)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('native', 'reference', 'report'):
        parser.add_argument(name, type=Path)
    parser.add_argument('--seed', type=int, default=73231)
    parser.add_argument('--count', type=int, default=2048)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument('--stress', action='store_true')
    mode.add_argument('--large', action='store_true')
    parser.add_argument('--rounds', type=int, default=1)
    args = parser.parse_args()
    if args.count < 1 or args.rounds < 1 or (args.rounds > 1 and not args.large):
        parser.error('positive counts required, timings only for large nets')
    if args.large:
        args.count = 4
    with tempfile.TemporaryDirectory() as root, ExitStack() as stack:
        source = Path(root)/'nets.txt'
        generate(source, args)
        report = dict(reference=FIT['REFERENCE'], count=args.count, seed=args.seed,
                      stress=args.stress, large=args.large, input_sha256=FIT['digest'](source))
        streams = {}
        for key, binary, operation in (('reference', args.reference, 'reverse'),
                                       ('in_place', args.reference, 'reverse-in-place'),
                                       ('raw', args.native, 'reverse-raw'),
                                       ('native', args.native, 'reverse'),
                                       ('checked', args.native, 'reverse-checked')):
            path = Path(root)/key
            rounds = args.rounds if key in ('reference', 'native', 'checked') else 1
            lines = subprocess.check_output([binary, source, path, str(rounds), operation],
                                            text=True, timeout=240).splitlines()
            report[key+'_sha256'] = FIT['digest'](path)
            streams[key] = stack.enter_context(path.open('rb'))
            if rounds > 1:
                report['rounds'] = rounds
                times = [float(line.split()[1]) for line in lines]
                m = rounds-1
                if len(times) != 2*m*args.count or any(
                        int(line.split()[0]) != (i//m) % 2 for i, line in enumerate(lines)):
                    raise ValueError('timing rows')
                report.setdefault('median_ns', {})[key] = [
                    statistics.median(times[j+min(5, m//3):j+m]) for j in range(0, len(times), m)]
        groups = defaultdict(Counter)
        worst = 0.
        for label, axes, net in cases(args):
            for axis in (0, 1):
                worst = max(worst, verify(streams, axes, net, axis, groups[label+'_'+'uv'[axis]]))
        if any(s.read(1) for s in streams.values()):
            raise ValueError('trailing records')
        totals = sum(groups.values(), Counter())
        report.update(groups=groups, worst=worst)
        args.report.write_text(json.dumps(report, indent=2, allow_nan=False)+'\n')
        print(totals, worst, report.get('median_ns', {}))
        if totals['shape_failed'] or totals['invalid_basis']:
            raise SystemExit(1)


if __name__ == '__main__':
    main()
