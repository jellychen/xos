"""Compare SMLib curve and surface interpolation, including all knots and control components."""

import argparse
from bisect import bisect_right
from collections import Counter
from decimal import Decimal, localcontext
import hashlib
import json
import math
from pathlib import Path
import random
import statistics
import struct
import subprocess
import tempfile

REFERENCE = 'NVIDIA USD BRep 3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5'
HEADER = struct.Struct('=6I')
POINT = struct.Struct('=4d')
KINDS = ('automatic', 'specified', 'weighted')


def axis(rng, degree, count):
    """Construct a clamped space on a nonunit domain by independent averaging."""
    lo, hi = rng.choice([(0., 1.), (-3., 7.), (13., 13.25), (-300., -2.)])
    steps = [rng.uniform(.5, 1.5) for _ in range(count-1)]
    values = [lo]+[lo+(hi-lo)*math.fsum(steps[:j])/math.fsum(steps)
                  for j in range(1, count-1)]+[hi]
    knots = ([lo]*(degree+1)+[math.fsum(values[j:j+degree])/degree
             for j in range(1, count-degree)]+[hi]*(degree+1))
    return values, knots


def cases(seed, count, regular=False):
    """Alternate automatic, prescribed and weighted fits across all supported degrees."""
    rng = random.Random(seed)
    for i in range(count):
        grid = i % 2
        kind = i//2 % 3
        mode = i//6 % 3
        p = 1+i//18 % 16
        q = (1+rng.randrange(1 if i % 13 == 0 else 16)) if grid else 0
        if regular:
            p = 2+i//18 % 2
            q = (2+i//36 % 2) if grid else 0
        w = p+1+rng.randrange(7 if grid else 24)
        h = q+1+rng.randrange(5) if grid else 1
        explicit = list(axis(rng, p, w)) if kind else []
        if kind and grid:
            explicit.extend(axis(rng, q, h))
        group = 0 if regular else i//18 % 19
        scale = rng.choice([.01, 1., 10., 1.e4])
        points = []
        for j in range(h):
            for k in range(w):
                x, y = k+rng.uniform(-.15, .15), j+rng.uniform(-.15, .15)
                z = math.sin(x*.4)*math.cos(y*.55)+rng.uniform(-.1, .1)
                if group == 1:
                    x, y, z = k, j, 0.
                elif group == 2 and grid and j == 0:
                    x, y, z = 1., 0., 0.
                elif group == 3:
                    z *= 5.
                elif group == 4 and grid:
                    x, y, z = 2., j, 1.
                elif group == 5 and not grid and k == 1 and w > 3:
                    points.append(points[-1])
                    continue
                weight = rng.uniform(.5, 2.) if kind == 2 else 1.
                points.append((scale*x*weight, scale*y*weight, scale*z*weight, weight))
        if kind and group == 7 and w > 3:
            explicit[0][2] = explicit[0][1]
        yield (w, h, p, q, kind, mode), explicit, points


def pack(values):
    return struct.pack(f'={len(values)}d', *values)


def generate(path, seed, count, regular=False):
    with path.open('wb') as stream:
        for header, explicit, points in cases(seed, count, regular):
            stream.write(HEADER.pack(*header))
            for values in explicit:
                stream.write(pack(values))
            stream.write(b''.join(POINT.pack(*pt) for pt in points))


def read(stream, w, h, p, q, kind, mode):
    flags = stream.read(2)
    if len(flags) != 2 or max(flags) > 1:
        raise ValueError('truncated or invalid status')
    result = {'status': flags}
    if flags[0]:
        result['parameters'] = stream.read(8*(w+(h if q else 0)))
    if flags[1]:
        result['knots'] = stream.read(8*(w+p+1+(h+q+1 if q else 0)))
        result['poles'] = stream.read(POINT.size*w*h)
        if len(result['poles']) != POINT.size*w*h:
            raise ValueError('truncated net')
    if not q and not kind and p == 1 and flags[0]:
        size = 8*(w+p+1)+POINT.size*w
        result['linear'] = stream.read(size)
        if len(result['linear']) != size:
            raise ValueError('truncated linear output')
    return result


def coefficients(knots, degree, count, t):
    """Evaluate the Cox-de Boor recurrence independently of the collocation solver."""
    if t == knots[-1]:
        return [(count-1, 1)]
    start = bisect_right(knots, t)-1
    row = {start: 1}
    for level in range(1, degree+1):
        nxt = {}
        for j, value in row.items():
            d = knots[j+level]-knots[j]
            if not d:
                continue
            nxt[j] = nxt.get(j, 0)+(t-knots[j])*value/d
            nxt[j-1] = nxt.get(j-1, 0)+(knots[j+level]-t)*value/d
        row = nxt
    return [(j, x) for j, x in row.items() if x]


def residual(header, samples, result):
    """Evaluate all returned samples with high-accuracy sums in homogeneous coordinates."""
    w, h, p, q, kind, _ = header
    values = [x for x, in struct.iter_unpack('=d', result['parameters'])]
    knots = [x for x, in struct.iter_unpack('=d', result['knots'])]
    poles = list(POINT.iter_unpack(result['poles']))
    if not all(math.isfinite(x) for x in values+knots) or not all(
            math.isfinite(x) for pt in poles for x in pt):
        raise ValueError('nonfinite solution')
    rows = [coefficients(knots[:w+p+1], p, w, t) for t in values[:w]]
    columns = [coefficients(knots[w+p+1:], q, h, t) for t in values[w:]] if q else [[(0, 1.)]]
    scale = max(1., max(abs(x) for pt in samples for x in pt))
    largest, worst = 0., None
    for j, column in enumerate(columns):
        for i, row in enumerate(rows):
            target = samples[w*j+i]
            terms = [(a*b, poles[w*y+x]) for y, b in column for x, a in row]
            for d in range(4 if kind == 2 else 3):
                value = math.fsum(f*pt[d] for f, pt in terms)
                if abs(value-target[d]) > largest:
                    largest, worst = abs(value-target[d]), (i, j, d)
    if largest <= 1.e-9*scale:
        return largest/scale, None
    i, j, d = worst
    with localcontext() as context:
        context.prec = 65
        exact = list(map(Decimal, knots))
        xs = coefficients(exact[:w+p+1], p, w, Decimal(values[i]))
        ys = coefficients(exact[w+p+1:], q, h, Decimal(values[w+j])) if q else [(0, 1)]
        value = sum(a*b*Decimal(poles[w*y+x][d]) for x, a in xs for y, b in ys)
        check = abs(value-Decimal(samples[w*j+i][d]))/Decimal(scale)
    return largest/scale, dict(position=worst, decimal_scaled=float(check))


def digest(path):
    value = hashlib.sha256()
    with path.open('rb') as stream:
        for block in iter(lambda: stream.read(1 << 20), b''):
            value.update(block)
    return value.hexdigest()


def compare(source, native, reference, seed, count, regular=False):
    tested, solved, spacing, changes = Counter(), Counter(), Counter(), Counter()
    failures, maxima, examples = Counter(), Counter(), {}
    confirmed, indices, worst = Counter(), [], {}
    linear, mismatches, categories = 0, [], Counter()
    totals = [{}, {}]
    with native.open('rb') as local, reference.open('rb') as original:
        for index, (header, _, points) in enumerate(cases(seed, count, regular)):
            name = ('surface_' if header[1] > 1 else 'curve_')+KINDS[header[4]]
            tested[name] += 1
            mine, theirs = read(local, *header), read(original, *header)
            for hashes, data in zip(totals, (mine, theirs)):
                digestor = hashes.setdefault(name, hashlib.sha256())
                digestor.update(HEADER.pack(*header))
                for part in data.values():
                    digestor.update(part)
            if 'linear' in mine:
                linear += 1
            if mine != theirs:
                mismatches.append(index)
                if (mine['status'] == bytes([1, 0]) and theirs['status'] == bytes([1, 1])
                        and mine.get('linear') == theirs['knots']+theirs['poles']
                        and mine['parameters'] == theirs['parameters']
                        and len(set(struct.unpack('=3d', theirs['knots'][:24]))) == 1):
                    categories['excess_start_multiplicity'] += 1
                else:
                    categories['other'] += 1
                for key in ('status', 'parameters', 'knots', 'poles', 'linear'):
                    if mine.get(key) != theirs.get(key):
                        changes[name+'_'+key] += 1
                        examples.setdefault(name+'_'+key, index)
            if mine['status'][0]:
                spacing[name] += 1
            if mine['status'][1]:
                solved[name] += 1
                error, detail = residual(header, points, mine)
                maxima[name] = max(maxima[name], error)
                if error > 1.e-9:
                    failures[name] += 1
                    indices.append(index)
                    if detail['decimal_scaled'] > 1.e-9:
                        confirmed[name] += 1
                    if name not in worst or detail['decimal_scaled'] > worst[name]['decimal_scaled']:
                        worst[name] = dict(index=index, header=header, **detail)
        if local.read(1) or original.read(1):
            raise ValueError('extra output')
    groups = [{key: h.hexdigest() for key, h in table.items()} for table in totals]
    return dict(reference=REFERENCE, seed=seed, count=count, regular=regular, tested=tested, solved=solved,
                linear=linear, mismatches=mismatches, categories=categories,
                native_groups=groups[0], reference_groups=groups[1],
                parameters=spacing, different=changes, residual_failures=failures,
                maximum_scaled=maxima, decimal_confirmed=confirmed, failed_indices=indices,
                worst=worst, examples=examples, input_sha256=digest(source),
                native_sha256=digest(native), reference_sha256=digest(reference))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('native', type=Path)
    parser.add_argument('reference', type=Path)
    parser.add_argument('report', type=Path)
    parser.add_argument('--seed', type=int, default=51659)
    parser.add_argument('--count', type=int, default=10080)
    parser.add_argument('--runs', type=int, default=1)
    parser.add_argument('--regular', action='store_true', help='regular quadratic and cubic data only')
    args = parser.parse_args()
    if min(args.count, args.runs) <= 0:
        parser.error('expected a positive fixture and run count')
    with tempfile.TemporaryDirectory() as tmp:
        source, native, reference = (Path(tmp)/key for key in ('input', 'native', 'reference'))
        generate(source, args.seed, args.count, args.regular)
        times = {'native': [], 'reference': []}
        for i in range(args.runs):
            order = [('native', args.native, native), ('reference', args.reference, reference)]
            for label, exe, dest in (reversed(order) if i % 2 else order):
                times[label].append(int(subprocess.check_output([exe, source, dest]))/1.e6)
            if not i:
                report = compare(source, native, reference, args.seed, args.count, args.regular)
                if report['different'] or report['residual_failures']:
                    break
            elif digest(native) != report['native_sha256'] or digest(reference) != report['reference_sha256']:
                raise ValueError('unstable output')
        if args.runs > 1 and len(times['native']) == args.runs:
            report['milliseconds'] = times
            report['median_ms'] = {label: statistics.median(t[1:]) for label, t in times.items()}
        args.report.write_text(json.dumps(report, indent=2, allow_nan=False)+'\n')
        print(report['solved'], report['different'], report['residual_failures'], report.get('median_ms'))
        if report['different'] or report['residual_failures']:
            print(report['examples'])
            raise SystemExit(1)


if __name__ == '__main__':
    main()
