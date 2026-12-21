"""Compare both parameter sequences with SMLib for homogeneous samples."""

import argparse
from collections import Counter, defaultdict
import json
import math
from pathlib import Path
import random
import runpy
import struct
import subprocess
import sys
import tempfile

FIT = runpy.run_path(str(Path(__file__).with_name('smlib-interpolation.py')))


def generate(path, seed, count):
    """Exercise changing weights, collapsed lines, missing components and tiny spans."""
    rng = random.Random(seed)
    records = []
    with path.open('wb') as stream:
        for index in range(count):
            grid, method = index % 2, index//2 % 3
            pattern = index//6 % 8
            w = rng.randrange(2, 18 if grid else 65)
            h = rng.randrange(2, 11) if grid else 1
            header = w, h, 1, grid, 3, method
            records.append(header)
            stream.write(FIT['HEADER'].pack(*header))
            for j in range(h):
                for i in range(w):
                    weight = rng.uniform(.25, 3.)
                    xyz = (i, j, rng.uniform(-1., 1.))
                    point = tuple(x*weight for x in xyz)+(weight,)
                    if pattern == 1:
                        point = (0., 0., 0., float(1+i*i+j))
                    elif pattern == 2:
                        point = (float(i), float(j), sys.float_info.max, weight)
                    elif pattern == 3:
                        point = (*xyz, -sys.float_info.max)
                    elif pattern == 4 and (j == 0 if grid else i < w-1):
                        point = (0., 0., 0., 1.)
                    elif pattern == 5 and grid:
                        point = (float(i), 0., 0., 1.)
                    elif pattern == 6:
                        point = (1.e-9*i, 2.e-9*j, 0., 1.)
                    elif pattern == 7:
                        point = (*xyz, (i-j) % 5 - 2.)
                    stream.write(FIT['POINT'].pack(*point))
    return records


def compare(records, native, reference):
    """Check stream sizes, endpoints and order independently of the binary comparison."""
    groups = defaultdict(Counter)
    with native.open('rb') as a, reference.open('rb') as b:
        for header in records:
            w, h, _, grid, _, mode = header
            key = ('surface' if grid else 'curve') + ('_uniform', '_chord', '_centripetal')[mode]
            stats = groups[key]
            stats['calls'] += 1
            x, y = FIT['read'](a, *header), FIT['read'](b, *header)
            if x != y or x['status'][1]:
                raise ValueError(f'unexpected spacing result in {key} at {stats["calls"]}')
            if not x['status'][0]:
                if not grid or not mode:
                    raise ValueError('unexpected rejection')
                stats['rejected'] += 1
                continue
            values = struct.unpack(f'={w+(h if grid else 0)}d', x['parameters'])
            for axis in (values[:w], values[w:]) if grid else (values,):
                if (axis[0] != 0. or axis[-1] != 1. or not all(map(math.isfinite, axis)) or
                        any(u > v for u, v in zip(axis, axis[1:]))):
                    raise ValueError('invalid parameter sequence')
                stats['values'] += len(axis)
        if a.read(1) or b.read(1):
            raise ValueError('trailing data')
    return groups


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('native', 'reference', 'report'):
        parser.add_argument(name, type=Path)
    parser.add_argument('--seed', type=int, default=61979)
    parser.add_argument('--count', type=int, default=30720)
    args = parser.parse_args()
    if args.count < 1:
        parser.error('sample count must be positive')
    with tempfile.TemporaryDirectory() as root:
        source, native, reference = (Path(root)/key for key in ('input', 'native', 'reference'))
        records = generate(source, args.seed, args.count)
        for exe, dest in ((args.native, native), (args.reference, reference)):
            subprocess.check_output([exe, source, dest], timeout=90)
        groups = compare(records, native, reference)
        digest = FIT['digest']
        report = dict(reference=FIT['REFERENCE'], seed=args.seed, count=args.count, groups=groups,
                      input_sha256=digest(source), native_sha256=digest(native), reference_sha256=digest(reference))
        if report['native_sha256'] != report['reference_sha256']:
            raise ValueError('changed spacing bytes')
        args.report.write_text(json.dumps(report, indent=2)+'\n')
        print(sum(groups.values(), Counter()))


if __name__ == '__main__':
    main()
