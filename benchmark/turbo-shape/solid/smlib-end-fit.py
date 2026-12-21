"""Compare original end constraints, automatic tangents, raw lines and exact knot stations."""

import argparse
from collections import Counter, defaultdict
import json
import math
from pathlib import Path
import random
import runpy
import statistics
import struct
import subprocess
import tempfile

FIT = runpy.run_path(str(Path(__file__).with_name('smlib-interpolation.py')))
HEADER = struct.Struct('=4I')
POLE = FIT['POINT']
NAMES = ('linear', 'derivatives', 'tangents', 'both', 'start', 'end',
         'weighted_both', 'weighted_start', 'weighted_end', 'exact', 'weighted_exact')


def magnitude(a):
    return math.sqrt(a[0]*a[0]+a[1]*a[1]+a[2]*a[2])


def parameters(points, mode):
    """Compute automatic stations, retaining the normalized chord accumulation order."""
    chords = [magnitude([a[d]-b[d] for d in range(3)]) for a, b in zip(points, points[1:])]
    length = 0.
    for h in chords:
        length += h
    if not mode:
        return [i*(1./len(chords)) for i in range(len(chords))]+[1.], length
    steps = chords if mode == 1 else list(map(math.sqrt, chords))
    total = 0.
    for step in steps:
        total += step
    values = [0.]
    for step in steps[:-1]:
        values.append(values[-1]+step/total)
    return values+[1.], length


def cases(args):
    rng = random.Random(args.seed)
    for i in range(args.count):
        kind, group = i % len(NAMES), i // len(NAMES)
        p = 1 if not kind else 2+group % (4 if args.modeling else 15)
        method = group//5 % 3
        count = max(4, p+1)+rng.randrange(8 if args.modeling else 24)
        if kind >= 9:
            count = p+2
        elif kind and group % 11 == 7:
            count = max(4, p-1) if kind in (1, 2, 3, 6) else p
        scale = rng.choice([.125, 1., 16., 1024.])
        weighted = kind in (6, 7, 8, 10)
        points = []
        for k in range(count):
            w = rng.uniform(.5, 2.) if weighted else 1.
            if weighted and (args.modeling or group % 4 == 2):
                w = 1.+.125*k/(count-1)
            x, y, z = k+rng.uniform(-.05, .05), math.sin(k*.43), rng.uniform(-.2, .2)
            points.append((x*scale*w, y*scale*w, z*scale*w, w))
        if not kind and group % 4 != 3:
            k = (0, count//2, count-2)[group % 4]
            points[k+1] = points[k]
        if kind < 3:
            values, length = parameters(points, method)
        else:
            lo, hi = rng.choice([(0., 1.), (-5., 3.), (12., 12.125)])
            values = [lo+(hi-lo)*k/(count-1) for k in range(count)]
            if not args.stress and kind < 9 and group % 3 == 1:
                for j in range(1, count-1):
                    values[j] += rng.uniform(-.2, .2)*(hi-lo)/(count-1)
            if args.stress and count > 4 and kind < 9:
                if group % 4 == 0:
                    values[2] = values[1]
                elif group % 4 == 1:
                    values[1] = math.nextafter(lo, hi)
                elif group % 4 == 2:
                    values[-2] = math.nextafter(hi, lo)
                else:
                    values = [lo+(hi-lo)*(k/(count-1))**4 for k in range(count)]
            length = None
        extra = []
        if kind >= 9:
            knot = values[1 if group % 2 else -2]
            extra = [lo]*(p+1)+[knot]+[hi]*(p+1)
        directions = []
        for side in range(2):
            xyz = [scale*rng.uniform(-2., 2.) for _ in range(3)]
            if kind in (1, 2) and (group//3) % 4 & (1 << side):
                xyz = [0.]*3
            dw = rng.uniform(-.4, .4) if weighted else 0.
            if weighted and (args.modeling or group % 4 == 2):
                dw = .125/(values[-1]-values[0])
            directions.append((*xyz, dw))
        yield (count, p, kind, method), values, extra, points, directions, length


def generate(path, args):
    with path.open('wb') as data:
        for header, values, extra, points, directions, _ in cases(args):
            data.write(HEADER.pack(*header))
            data.write(FIT['pack'](values+extra))
            for pole in points+directions:
                data.write(POLE.pack(*pole))


def read(stream, n, p):
    status = stream.read(1)
    if status == bytes([0]):
        return None
    record = stream.read((n+p+1)*8+n*POLE.size)
    if status != bytes([1]) or len(record) != (n+p+1)*8+n*POLE.size:
        raise ValueError('invalid fit record')
    return record


def validate(record, case, stats):
    """Use independent Cox-de Boor values and endpoint differences, including weight derivatives."""
    (count, p, kind, _), values, _, points, directions, length = case
    size = (len(record)-8*(p+1))//40
    knots = struct.unpack_from(f'={size+p+1}d', record)
    poles = list(POLE.iter_unpack(record[8*len(knots):]))
    if any(not math.isfinite(x) for x, in struct.iter_unpack('=d', record)):
        raise ValueError('nonfinite fit')
    if not kind:
        if poles != points or knots[1:-1] != tuple(values):
            raise ValueError('wrong linear data')
        stats['excess_multiplicity'] += max(Counter(knots).values()) > 2
        stats['descending'] += any(a > b for a, b in zip(knots, knots[1:]))
        return 0.
    if any(h[3] <= 0. for h in poles):
        stats['nonpositive'] += 1
    scale = max(1., max(abs(x) for h in points for x in h))
    peak = 0.
    for t, point in zip(values, points):
        row = FIT['coefficients'](knots, p, size, t)
        for d in range(4):
            delta = abs(math.fsum(x*poles[k][d] for k, x in row)-point[d])
            peak = max(peak, delta/scale)
    stats['stations'] += count
    if peak > 1.e-9:
        stats['position_failed'] += 1
    for side in range(2):
        if kind >= 9 or (side and kind in (4, 7)) or (not side and kind in (5, 8)):
            continue
        a, b = (poles[-2], poles[-1]) if side else (poles[0], poles[1])
        width = knots[-1]-knots[size-1] if side else knots[p+1]-knots[0]
        measured = [p*(y-x)/width for x, y in zip(a, b)]
        expected = directions[side]
        if kind in (1, 2) and magnitude(expected) == 0.:
            stats['estimated'] += 1
            # Independently differentiate the cubic Lagrange interpolant at the selected end.
            samples = points[-4:] if side else points[:4]
            nodes, _ = parameters(samples, 1)
            t = nodes[-1] if side else nodes[0]
            def slope(j):
                other = [v for k, v in enumerate(nodes) if k != j]
                return math.fsum(math.prod(t-v for v in other if v != u) for u in other) / math.prod(nodes[j]-v for v in other)
            expected = [math.fsum(slope(j)*samples[j][d] for j in range(4)) for d in range(3)]+[0.]
        if kind == 2 or kind == 1 and magnitude(directions[side]) == 0.:
            expected = [x/magnitude(expected)*length for x in expected]
        delta = max(abs(x-y) for x, y in zip(measured, expected))/max(1., *map(abs, expected))
        stats['endpoints'] += 1
        stats['derivative_failed'] += delta > 1.e-9
        peak = max(peak, delta)
    return peak


def compare(native, reference, checks, args):
    flags = checks.read_bytes()
    if len(flags) != args.count or max(flags) > 1:
        raise ValueError('incomplete station checks')
    groups, worst, examples = defaultdict(Counter), {}, []
    with native.open('rb') as a, reference.open('rb') as b:
        for i, case in enumerate(cases(args)):
            (n, p, kind, _), *_ = case
            name = NAMES[kind]
            stats = groups[name]
            stats['calls'] += 1
            size = n+(0 if not kind or kind>=9 else 2 if kind in (1, 2, 3, 6) else 1)
            x, y = read(a, size, p), read(b, size, p)
            if x != y:
                why = ('status' if x is None or y is None else
                       'knots' if x[:8*(size+p+1)] != y[:8*(size+p+1)] else 'controls')
                stats['different'] += 1
                stats[why] += 1
                if len(examples) < 20:
                    examples.append((i, name, why))
            if x is None:
                if flags[i]:
                    raise ValueError('accepted absent curve')
                stats['rejected'] += 1
                continue
            issues = stats['nonpositive'] + stats['position_failed'] + stats['excess_multiplicity'] + stats['descending']
            peak = validate(x, case, stats)
            flagged = issues != stats['nonpositive'] + stats['position_failed'] + stats['excess_multiplicity'] + stats['descending']
            if flagged:
                stats['unsafe'] += 1
            if flags[i]:
                stats['constructed' if not kind else 'checked'] += 1
                if flagged:
                    stats['accepted_issue'] += 1
            if name not in worst or peak > worst[name]['error']:
                worst[name] = dict(index=i, error=peak)
        if a.read(1) or b.read(1):
            raise ValueError('unconsumed output')
    return dict(groups=groups, worst=worst, examples=examples)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('native', 'reference', 'report'):
        parser.add_argument(name, type=Path)
    parser.add_argument('--count', type=int, default=11264)
    parser.add_argument('--runs', type=int, default=1)
    parser.add_argument('--seed', type=int, default=78313)
    modes = parser.add_mutually_exclusive_group()
    modes.add_argument('--stress', action='store_true')
    modes.add_argument('--modeling', action='store_true')
    args = parser.parse_args()
    if min(args.count, args.runs)<1:
        parser.error('expected positive sample and run counts')
    digest = FIT['digest']
    with tempfile.TemporaryDirectory() as root:
        source, native, reference = (Path(root)/key for key in ('input', 'native', 'reference'))
        generate(source, args)
        times = dict(native=[], reference=[])
        for i in range(args.runs):
            jobs = [('native', args.native, native), ('reference', args.reference, reference)]
            for name, exe, dest in (reversed(jobs) if i%2 else jobs):
                times[name].append(int(subprocess.check_output([exe, source, dest], timeout=90))/1.e6)
            hashes = digest(native), digest(reference)
            if i and hashes != expected:
                raise ValueError('unstable result')
            expected = hashes
        checks = Path(root)/'checks'
        subprocess.check_output([args.native, source, native, checks], timeout=180)
        if digest(native) != hashes[0]:
            raise ValueError('checking modified native output')
        report = compare(native, reference, checks, args)
        report['checked_sha256'] = digest(checks)
        report.update(seed=args.seed, count=args.count, stress=args.stress, modeling=args.modeling,
                      reference=FIT['REFERENCE'], input_sha256=digest(source),
                      native_sha256=hashes[0], reference_sha256=hashes[1])
        if args.runs > 1:
            report.update(milliseconds=times, median_ms={k:statistics.median(v[1:]) for k,v in times.items()})
        args.report.write_text(json.dumps(report, indent=2, allow_nan=False)+'\n')
        total = sum(report['groups'].values(), Counter())
        print(total, report['examples'], report.get('median_ms'))
        if any(total[k] for k in ('different', 'accepted_issue', 'nonpositive', 'position_failed', 'derivative_failed', 'excess_multiplicity', 'descending')):
            raise SystemExit(1)


if __name__ == '__main__':
    main()
