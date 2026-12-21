"""Replay the NL_LEFT collocation boundary in both curves and U-fast grids."""

import argparse
from collections import Counter, defaultdict
import json
from pathlib import Path
import random
import runpy
import subprocess
import tempfile

FIT = runpy.run_path(str(Path(__file__).with_name('smlib-interpolation.py')))


def generate(source, seed, count):
    """Place a sample on the only interior knot at either edge of the active band."""
    rng = random.Random(seed)
    cases = []
    with source.open('wb') as f:
        for i in range(count):
            axis = ('curve', 'u', 'v')[i % 3]
            kind = 1 + i//3 % 2
            side = i//6 % 2
            degree = 2+i//12 % 15
            w, h = (3, degree+2) if axis == 'v' else (degree+2, 1 if axis == 'curve' else 3)
            p, q = (2, degree) if axis == 'v' else (degree, 0 if axis == 'curve' else 2)
            header = w, h, p, q, kind, 0
            cases.append((axis+('_weighted' if kind==2 else ''), header))
            f.write(FIT['HEADER'].pack(*header))
            for n, d in [(w, p), (h, q)]:
                if d:
                    t = [j/(n-1) for j in range(n)]
                    inner = [] if n == 3 else [t[-2 if side else 1]]
                    f.write(FIT['pack'](t + [0.]*(d+1) + inner + [1.]*(d+1)))
            for y in range(h):
                for x in range(w):
                    weight = rng.uniform(.5, 2.) if kind==2 else 1.
                    f.write(FIT['POINT'].pack(x*weight, y*weight, rng.uniform(-1., 1.)*weight, weight))
    return cases


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('native', 'reference', 'report'):
        parser.add_argument(name, type=Path)
    parser.add_argument('--before', type=Path)
    parser.add_argument('--seed', type=int, default=53017)
    parser.add_argument('--count', type=int, default=11520)
    args = parser.parse_args()
    if args.count < 1:
        parser.error('sample count must be positive')
    with tempfile.TemporaryDirectory() as root:
        source = Path(root)/'stations'
        cases = generate(source, args.seed, args.count)
        report = dict(reference=FIT['REFERENCE'], seed=args.seed, count=len(cases),
                      input_sha256=FIT['digest'](source))
        oracle = Path(root)/'oracle'
        subprocess.check_output([args.reference, source, oracle])
        report['reference_sha256'] = FIT['digest'](oracle)
        for label, binary in [('native', args.native), ('before', args.before)]:
            if not binary:
                continue
            dest = Path(root)/label
            subprocess.check_output([binary, source, dest])
            groups = defaultdict(Counter)
            with dest.open('rb') as current, oracle.open('rb') as reference:
                for key, header in cases:
                    row = groups[key]
                    a, b = FIT['read'](current, *header), FIT['read'](reference, *header)
                    row['calls'] += 1
                    row['different'] += a != b
                    row['rejected'] += not a['status'][1]
                    row['reference_rejected'] += not b['status'][1]
                    row['status'] += a['status'] != b['status']
                if current.read(1) or reference.read(1):
                    raise ValueError('trailing records')
            report[label] = dict(groups=groups, sha256=FIT['digest'](dest))
            print(label, sum(groups.values(), Counter()))
        args.report.write_text(json.dumps(report, indent=2)+'\n')
        if report['native']['sha256'] != report['reference_sha256']:
            raise SystemExit(1)


if __name__ == '__main__':
    main()
