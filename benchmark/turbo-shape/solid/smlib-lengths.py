"""Compare curve measurement against separately compiled NVIDIA USD BRep SMLib."""

import argparse
from collections import Counter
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
FIELDS = {'length': (0, 2), 'parameter': (2, 5), 'frame': (5, 12), 'midpoint': (12, 16),
          'point': (16, 26)}
ROW = struct.Struct('=26d')


def generate(path, count, seed):
    """Sample clamped splines with repeated knots and four precision settings."""
    rng = random.Random(seed)
    with path.open('w') as out:
        for index in range(count):
            degree = index % 16 + 1
            group = index // 16
            a, b = rng.choice([(0., 1.), (-5., 3.), (.125, .15625), (10., 27.5)])
            mid = a + (b-a)*rng.uniform(.32, .68)
            mult = rng.choice([1, max(1, degree-1), degree, rng.randint(1, degree)])
            inner = [a+(mid-a)*.75, *([mid]*mult), mid+(b-mid)*.25] if group % 4 else []
            knots = [a]*(degree+1) + inner + [b]*(degree+1)
            size = len(knots)-degree-1
            scale = rng.choice([.0001, 1., 10000.])
            poles = []
            for _ in range(size):
                w = 1. if group % 5 == 0 else 2.**rng.uniform(-3, 3)
                poles.extend([*(w*rng.uniform(-scale, scale) for _ in range(3)), w])
            lo, hi = rng.choice([(a, b), (a, mid), (mid, b),
                                 (rng.uniform(a, mid), rng.uniform(mid, b))])
            t = rng.choice([a, b, mid, rng.uniform(a, b)])
            start = rng.choice([lo, hi, mid, rng.uniform(a, b)])
            distance = scale*rng.choice([0., 100., -100., rng.uniform(-1., 1.),
                                         rng.uniform(-2., 2.), rng.uniform(-4., 4.)])
            eps = rng.choice([1.e-10, 1.e-8, 1.e-6, 1.e-4])
            print(degree, size, *knots, *poles, lo, hi, eps, start, distance, t,
                  int(rng.random() < .5), file=out)


def circles(path):
    """Recreate the full circle and reversed spline in CheckCurveMetrics."""
    with path.open('w') as out:
        knots = [0., 0., 0., .25, .25, .5, .5, .75, .75, 1., 1., 1.]
        poles = []
        for i in range(8):
            t = i*math.pi/4
            w = math.cos(math.pi/4) if i%2 else 1.
            poles.append((w+4.*math.cos(t), 2.*w+4.*math.sin(t), 3.*w, w))
        poles.append(poles[0])
        # Keep the legacy negative interval as a third measurement fixture.
        for sign, start in ((1., 0.), (-1., 1.), (-1., 0.)):
            domain = knots if sign > 0. or start else [-t for t in reversed(knots)]
            points = poles if sign > 0. else poles[::-1]
            for i in range(257):
                distance = sign*(8.*math.pi*(i/256.))
                t = (start+sign*(i/256.)) if start else sign*(i/256.)
                print(2, 9, *domain, *(v for p in points for v in p),
                      domain[0], domain[-1], 1.e-10, start, distance, t, 0, file=out)


def difficult(path):
    """Null spans, returning arcs, stationary ends, small intervals and shared Rust cases."""
    from curves import cases
    circles(path)
    with path.open('a') as out:
        for poles in ((1, 0, 0, 1, 1, 0, 0, 1, 1, 0, 0, 1), (0, 0, 0, 1, 1, 0, 0, 1, 0, 0, 0, 1),
                      (0, 0, 0, 1, 0, 0, 0, 1, 1, 0, 0, 1), (0, 0, 0, 1, 1, 1, 0, 1, 1, 0, 0, 1)):
            for lo, hi in ((0, 1), (0, 1e-11), (.5, .5), (.25, .5), (.99, 1)):
                for start in (0, 1, .5):
                    for dist in (0, -1, 1, .1, -.1, 1.000000001, 1.e-12):
                        print(2, 3, 0, 0, 0, 1, 1, 1, *poles, lo, hi, 1.e-10, start, dist, .5, 1, file=out)
        for d, n in ((1, 128), (2, 72), (4, 96), (9, 115), (16, 129)):
            knots = [0.]*(d+1) + [i/(n-d) for i in range(1, n-d)] + [1.]*(d+1)
            poles = []
            for i in range(n):
                w = 1.+(i % 3)/8.
                poles.extend((i*w, math.sin(i)*w, math.cos(i)*w, w))
            for distance in (-800., -12., 0., .1, 20., 800.):
                print(d, n, *knots, *poles, 0., 1., 1.e-10, .35, distance, .5, 0, file=out)
        for row in cases(4096):
            d, n, t, lo, hi = row[9:14]
            if lo > hi:
                continue
            end = 14+d+n+1
            controls = []
            for i, w in enumerate(row[end:end+n]):
                k = end+n+3*i
                controls.extend([*(w*u for u in row[k:k+3]), w])
            start, distance = (hi, -row[5]) if row[6] else (lo, row[5])
            print(d, n, *row[14:end], *controls, lo, hi, 1.e-10, start, distance, t,row[6],file=out)
    with path.open() as data:
        return sum(1 for _ in data)


def checksum(rows):
    """Fold alternating parameter and position bits for the fixed C++ test."""
    value = 14695981039346656037
    for i in range(257):
        for row in (rows[i],rows[i+257]):
            for x in (row[17], *row[19:22]):
                value ^= struct.unpack('=Q', struct.pack('=d',x))[0]
                value = value*1099511628211 % (1<<64)
    return hex(value)


def geometry(path):
    """Report the strict analytic circle threshold independently of bit parity."""
    rows = list(ROW.iter_unpack(path.read_bytes()))
    errors = []
    for j in (0, 257):
        for i in range(257):
            expected = (1.+4.*math.cos(i*math.pi/128.), 2.+4.*math.sin(i*math.pi/128.), 3.)
            errors.append(math.dist(rows[j+i][19:22], expected))
    from curves import cases
    shared = [c for c in cases(4096) if c[12] <= c[13]]
    unexpected = []
    for case, row in zip(shared, rows[-len(shared):], strict=True):
        if (case[5] >= 0. and (case[12], case[13]) == (0., 1.) and
                case[5] < row[1] and row[2] and row[4]):
            unexpected.append(case[0])
    return dict(unexpected_full_domain_past_end=unexpected,
                circle_samples=len(errors), outside_1e_9=sum(e >= 1.e-9 for e in errors),
                maximum=max(errors), reference_checksum=checksum(rows),
                negative_domain_checksum=checksum(rows[:257]+rows[514:771]))


def compare(source, native, reference):
    """Include signed zero and all output status fields in each comparison."""
    errors = Counter()
    accepted = Counter()
    examples = {}
    with source.open() as rows, native.open('rb') as left, reference.open('rb') as right:
        for index, line in enumerate(rows):
            x, y = left.read(ROW.size), right.read(ROW.size)
            a, b = ROW.unpack(x), ROW.unpack(y)
            if not all(map(math.isfinite, a+b)):
                raise ValueError(f'nonfinite record {index}')
            for name, (lo, hi) in FIELDS.items():
                if b[lo]:
                    accepted[name] += 1
                if x[8*lo:8*hi] != y[8*lo:8*hi]:
                    errors[name] += 1
                    examples.setdefault(name, dict(index=index, native=a[lo:hi], reference=b[lo:hi]))
        if left.read(1) or right.read(1):
            raise ValueError('extra output')
    return dict(different=errors, accepted=accepted, examples=examples)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('native', type=Path)
    parser.add_argument('reference', type=Path)
    parser.add_argument('output', type=Path)
    parser.add_argument('--seed', type=int, default=76121)
    parser.add_argument('--count', type=int, default=10000)
    parser.add_argument('--runs', type=int, default=1)
    parser.add_argument('--edges', action='store_true')
    parser.add_argument('--strict-shape', action='store_true')
    args = parser.parse_args()
    if args.strict_shape and not args.edges:
        parser.error('--strict-shape requires --edges')
    if min(args.count, args.runs) < 1:
        parser.error('positive count and runs required')
    with tempfile.TemporaryDirectory() as tmp:
        source, native, reference = (Path(tmp)/s for s in ('input', 'native', 'reference'))
        if args.edges:
            args.count = difficult(source)
            args.seed = None
        else:
            generate(source, args.count, args.seed)
        timings = {'native': [], 'reference': []}
        for i in range(args.runs):
            order = [('native', args.native, native), ('reference', args.reference, reference)]
            for key, binary, path in (order if i % 2 == 0 else reversed(order)):
                nanos = float(subprocess.check_output([binary, source, path]))
                timings[key].append(nanos/1.e6)
            result = compare(source, native, reference)
            if result['different']:
                break
        result.update(reference=REFERENCE, count=args.count, seed=args.seed,
                      input_sha256=hashlib.sha256(source.read_bytes()).hexdigest(),
                      reference_sha256=hashlib.sha256(reference.read_bytes()).hexdigest(),
                      native_sha256=hashlib.sha256(native.read_bytes()).hexdigest())
        if args.edges:
            result['analytic'] = geometry(reference)
        if args.runs > 1 and not result['different']:
            result['milliseconds'] = timings
            result['median_ms'] = {k: statistics.median(v[1:]) for k, v in timings.items()}
        args.output.write_text(json.dumps(result, indent=2, allow_nan=False)+'\n')
        print(args.count, dict(result['different']), result['examples'], result.get('median_ms'))
        if result['different'] or (args.strict_shape and (
                result['analytic']['outside_1e_9'] or
                result['analytic']['unexpected_full_domain_past_end'])):
            raise SystemExit(1)


if __name__ == '__main__':
    main()
