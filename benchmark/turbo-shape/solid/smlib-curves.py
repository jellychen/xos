"""Check rational curve evaluation, knot operations and side selection against pinned SMLib."""

import argparse
from bisect import bisect_right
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


def fixtures(path, count, seed):
    rng = random.Random(seed)
    with path.open('w') as out:
        for i in range(count):
            degree = i % 16 + 1
            group = i // 16
            a, b = [(0., 1.), (-5., 3.), (.125, .15625), (10., 27.5)][group % 4]
            mid = a + (b-a)*rng.uniform(.32, .68)
            mult = [1, max(1, degree-1), degree, rng.randint(1, degree)][(group//4) % 4]
            inner = [a+(mid-a)*rng.uniform(.1, .85), *([mid]*mult),
                     mid+(b-mid)*rng.uniform(.15, .9)]
            knots = [a]*(degree+1) + inner + [b]*(degree+1)
            size = len(knots)-degree-1
            print(degree, size, file=out)
            print(*knots, file=out)
            for j in range(size):
                w = 1. if group % 5 == 0 else 2.**rng.uniform(-3, 3)
                scale = (1.e-4, 1., 1.e4)[group % 3]
                p = tuple(rng.uniform(-scale, scale)*w for _ in range(3))
                print(*p, w, file=out)
            print(a, b, mid, math.nextafter(mid, a), math.nextafter(mid, b),
                  inner[0], inner[-1], *(rng.uniform(a, b) for _ in range(3)), file=out)
            insert = [rng.uniform(a, b), mid, inner[-1]][(group//2) % 3]
            cut = [rng.uniform(a, b), mid, mid+5.e-7*(b-a), a+1.e-8*(b-a),
                   mid-2.e-6*(b-a), math.nextafter(mid, b), b-1.e-8*(b-a)][group % 7]
            lo = [a, inner[0], rng.uniform(a, mid), mid][group % 4]
            hi = [inner[-1], b, rng.uniform(mid, b), b][(group//4) % 4]
            print(insert, cut, lo, hi, file=out)


def de_boor(knots, poles, degree, t):
    """De Boor interpolation of the input polygon independent of the basis table."""
    end = min(bisect_right(knots, t)-1, len(poles)-1)
    start = end-degree
    row = list(poles[start:end+1])
    for level in range(1, degree+1):
        for j in range(degree, level-1, -1):
            i = start+j
            u = (t-knots[i])/(knots[i+degree-level+1]-knots[i])
            x, y, z, w = row[j-1]
            a, b, c, d = row[j]
            row[j] = ((1-u)*x+u*a, (1-u)*y+u*b, (1-u)*z+u*c, (1-u)*w+u*d)
    x, y, z, w = row[-1]
    return x/w, y/w, z/w


def check_shape(path, count, output, step):
    """Compare the source to positions, successful edits and their seam endpoints."""
    worst = Counter()
    samples = Counter()
    failed = Counter()
    threshold = 1.e-11
    with path.open() as data, output.open('rb') as stream:
        for i in range(count):
            degree, n = map(int, data.readline().split())
            knots = list(map(float, data.readline().split()))
            poles = [tuple(map(float, data.readline().split())) for _ in range(n)]
            stations = list(map(float, data.readline().split()))
            insert, cut, lo, hi = map(float, data.readline().split())
            a, b = knots[0], knots[-1]
            seam = next((k for k in knots if abs(k-cut) < (b-a)*1.e-6), cut)
            length = max(math.hypot(x, y, z)/w for x, y, z, w in poles)
            cache = {}

            def check(name, t, position):
                if t not in cache:
                    cache[t] = de_boor(knots, poles, degree, t)
                error = math.dist(cache[t], position)/length
                samples[name] += 1
                worst[name] = max(error, worst[name])
                if not error <= threshold:
                    failed[name] += 1

            for t in stations:
                check('point', t, struct.unpack('=3d', read_block(stream)))
                for _ in range(step-1):
                    read_block(stream)
            for name, start, stop, valid in (
                    ('insert', a, b, knots.count(insert) < degree),
                    ('split_left', a, seam, a < seam < b),
                    ('split_right', seam, b, a < seam < b),
                    ('segment', lo, hi, True)):
                block = read_block(stream)
                if bool(block) != valid:
                    failed[name+'_status'] += 1
                if not block:
                    continue
                values = memoryview(block).cast('d')
                size = int(values[0])
                k = list(values[1:size+1])
                p = list(struct.iter_unpack('=4d', values[1+size:]))
                if k[0] != start or k[-1] != stop or len(k) != len(p)+degree+1:
                    failed[name+'_domain'] += 1
                    continue
                for t in (start, start+(stop-start)*.375, stop):
                    check(name, t, de_boor(k, p, degree, t))
    return dict(samples=samples, max_relative_to_pole_norm=worst,
                threshold=threshold, failed=failed)


def read_block(src):
    n, = struct.unpack('=I', src.read(4))
    if n > 2048:
        raise ValueError(n)
    data = src.read(n*8)
    if len(data) != n*8:
        raise ValueError('truncated result')
    return data


def compare(native, reference, count, path, shape):
    sizes = Counter()
    rejected = Counter()
    differences = Counter()
    components = Counter()
    first = {}
    digest = hashlib.sha256()
    sides = ['basis', 'jet1', 'jet2', 'jet3', 'jet4', 'uv', 'sides', 'uv_point', 'uv_jet', 'polynomial']
    stations = ['point', 'zero'] + sides*2
    edits = ['insert', 'split_left', 'split_right', 'segment']
    labels = stations*10 + edits
    with native.open('rb') as new, reference.open('rb') as old:
        for i in range(count):
            for j, name in enumerate(labels):
                actual, expected = read_block(new), read_block(old)
                digest.update(struct.pack('=I', len(expected)//8))
                digest.update(expected)
                sizes[name] += 1
                components[name] += len(expected)//8
                if not expected:
                    rejected[name] += 1
                if actual == expected:
                    continue
                differences[name] += 1
                if name not in first:
                    offset = next((k for k in range(0, min(len(actual), len(expected)), 8)
                                   if actual[k:k+8] != expected[k:k+8]), min(len(actual), len(expected)))
                    def field(data):
                        return struct.unpack_from('=d', data, offset)[0] if offset < len(data) else None
                    first[name] = dict(curve=i, block=j, field=offset//8,
                                       native=field(actual), smlib=field(expected))
        if new.read(1) or old.read(1):
            raise ValueError('trailing comparison data')
    audit = check_shape(path, count, native, len(stations)) if shape else None
    return dict(shape=audit, samples=sizes, components=components, rejected=rejected,
                different=differences, first=first, sha256=digest.hexdigest())


def timing(path, scratch, native, reference):
    data = [[], []]
    sums = []
    for run in range(5):
        for index in ((0, 1) if run % 2 == 0 else (1, 0)):
            binary = (native, reference)[index]
            rows = subprocess.check_output([binary, path, scratch, '100'], text=True).splitlines()
            if len(rows) != 256:
                raise ValueError('incomplete timing')
            values = [row.split() for row in rows]
            sums.append([v[2] for v in values])
            data[index].append(sum(float(v[1]) for v in values)/1.e6)
    if any(s != sums[0] for s in sums):
        raise ValueError('timing checksum mismatch')
    return dict(evaluations=256000, native_ms=data[0], smlib_ms=data[1],
                median_ms=[statistics.median(x) for x in data])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('native')
    parser.add_argument('reference')
    parser.add_argument('output', type=Path)
    parser.add_argument('--count', type=int, default=10000)
    parser.add_argument('--seed', type=int, default=60017)
    parser.add_argument('--timing', action='store_true')
    parser.add_argument('--shape', action='store_true', help='Also validate against de Boor interpolation')
    args = parser.parse_args()
    if args.count < 1:
        parser.error('positive curve count required')
    with tempfile.TemporaryDirectory() as tmp:
        path, a, b = (Path(tmp)/name for name in ('curves', 'native', 'smlib'))
        fixtures(path, args.count, args.seed)
        for binary, output in ((args.native, a), (args.reference, b)):
            subprocess.run([binary, path, output], check=True)
        result = compare(a, b, args.count, path, args.shape)
        result.update(reference='NVIDIA USD BRep 3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5',
                      count=args.count, seed=args.seed, input_sha256=hashlib.sha256(path.read_bytes()).hexdigest())
        if args.timing and not result['different']:
            fixtures(path, 256, args.seed)
            result['timing'] = timing(path, a, args.native, args.reference)
    args.output.write_text(json.dumps(result, indent=2, allow_nan=False)+'\n')
    print(result['samples'], result['different'])
    if result['different'] or (args.shape and result['shape']['failed']):
        raise SystemExit(1)


if __name__ == '__main__':
    main()
