"""Compare complete Bezier coefficients before timing cyclic and open planar fits."""

import argparse
import json
from math import isfinite
from pathlib import Path
import random
from statistics import median
import subprocess


def inputs(periodic):
    rng = random.Random(172616)
    for i in range(256):
        n = (8, 16, 32, 64)[i % 4]
        points = [[rng.uniform(-50., 50.), rng.uniform(-50., 50.)] for _ in range(n)]
        if periodic:
            points[-1] = points[0]
        yield ' '.join(map(str, [int(periodic), n, *(v for point in points for v in point)]))


def compare(args, periodic):
    data = ('\n'.join(inputs(periodic))+'\n').encode()
    times = [[], []]
    worst = 0.
    count = 0
    for i in range(5):
        results = []
        for side in ((0, 1) if i % 2 == 0 else (1, 0)):
            exe = (args.reference, args.candidate)[side]
            run = subprocess.run([exe, '128'], input=data, capture_output=True, check=True)
            ns, checksum = run.stderr.split()
            times[side].append(int(ns))
            results.append((list(map(float, run.stdout.split())), float(checksum)))
        (a, x), (b, y) = results
        if not all(map(isfinite, a+b+[x, y])) or len(a) != 59392 or len(a) != len(b):
            raise ValueError('missing or invalid controls')
        if abs(x-y) > 1.e-8*max(1., abs(x), abs(y)):
            raise ValueError('timed checksum mismatch')
        count = len(a)
        worst = max(worst, max(abs(u-v) for u, v in zip(a, b)))
        if worst > 1.e-9:
            raise ValueError('fit comparison failed')
    return dict(curves_per_run=256*128, scalars_per_pass=count, max_error=worst,
                reference_ns=times[0], candidate_ns=times[1],
                median_ratio=median(times[0])/median(times[1]))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('reference', type=Path)
    parser.add_argument('candidate', type=Path)
    parser.add_argument('output', type=Path)
    args = parser.parse_args()
    result = dict(open=compare(args, False), cyclic=compare(args, True))
    args.output.write_text(json.dumps(result, indent=2, allow_nan=False)+'\n')
    print(result)


if __name__ == '__main__':
    main()
