"""Replay line overlaps on all four natural edges against the original GlobalLineIntersect."""

import argparse
from collections import Counter
import json
from pathlib import Path
import random
import runpy


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('native')
    parser.add_argument('smlib')
    parser.add_argument('output', type=Path)
    parser.add_argument('--count', type=int, default=10000, help='samples per edge')
    args = parser.parse_args()
    if args.count < 1:
        parser.error('expected a positive count')
    helpers = runpy.run_path(str(Path(__file__).with_name('surface-lines.py')))
    run = helpers['run']
    rng = random.Random(25013)
    rows = []
    for _ in range(args.count):
        t = rng.uniform(-1., 2.)
        scale = rng.choice([-1., 1.]) * 10.**rng.uniform(-1., 1.)
        for name, query in (
                ('u_min', (0., 3*t, 2., 0., scale, 0.)),
                ('v_min', (4*t, 0., 2., scale, 0., 0.)),
                ('u_max', (4., 3*t, 2., 0., scale, 0.)),
                ('v_max', (4*t, 3., 2., scale, 0., 0.))):
            rows.append((name, query, None))
    result = dict(reference='NVIDIA USD BRep 3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5',
                  method='SmSurface::GlobalLineIntersect', seed=25013, count=len(rows))
    for mode in ('--line-trial', '--line-ranges'):
        actual = list(run([args.native, mode], rows))
        baseline = list(run([args.smlib] + ([mode] if mode == '--line-ranges' else []), rows))
        equal = Counter()
        first = {}
        failures = []
        for i, ((name, query, _), (_, a), (_, b)) in enumerate(zip(rows, actual, baseline, strict=True)):
            if b is not None and helpers['identical'](a, b):
                equal[name] += 1
            else:
                failures.append(i)
                first.setdefault(name, dict(index=i, query=query, native=a, smlib=b))
        result[mode] = dict(bit_equal=equal, different=failures, first=first)
        print(mode, equal, 'different', len(failures))
    args.output.write_text(json.dumps(result, indent=2, allow_nan=False)+'\n')
    if any(result[mode]['different'] for mode in ('--line-trial', '--line-ranges')):
        raise SystemExit(1)


if __name__ == '__main__':
    main()
