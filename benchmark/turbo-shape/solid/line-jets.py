"""Compare SMLib derivative values in binary64, including signs of zero."""

import argparse
import json
import math
from pathlib import Path
import random
from statistics import median
import struct
import subprocess


def samples(rng, count):
    knots = (0., .25, .5, .75, 1.)
    for i in range(count):
        case = (i // 2) % 10
        if i % 2 == 0:
            u, v = rng.random(), rng.random()
            if case == 0:
                u, v = rng.choice(knots), rng.choice(knots)
            elif case == 1:
                u = rng.choice(knots)
            elif case == 2:
                v = rng.choice(knots)
            elif case == 3:
                u = math.nextafter(.5, rng.choice((0., 1.)))
            elif case >= 6:
                u, v = .5 + u/4, v/4
        yield u, v, 1 + i % 2


def evaluate(binary, data, count):
    run = subprocess.run([binary, '--line-jets'], input=data, text=True, capture_output=True, check=True)
    lines = run.stdout.splitlines()
    if len(lines) != count:
        raise ValueError((binary, len(lines), count))
    for i, line in enumerate(lines):
        ns, *values = line.split()
        if len(values) != (18 if i % 2 else 9):
            raise ValueError(line)
        yield int(ns), tuple(map(float, values))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('native')
    parser.add_argument('smlib')
    parser.add_argument('output', type=Path)
    parser.add_argument('--per-pair', type=int, default=5000)
    args = parser.parse_args()
    if args.per_pair < 20 or args.per_pair % 2:
        parser.error('use an even number of at least 20 probes per pair')
    seed = 94041
    rng = random.Random(seed)
    degrees = [(p, p) for p in range(1, 17)] + [(1, 3), (2, 5), (7, 2), (16, 1)]
    result = dict(seed=seed, pairs={}, probes=0, unequal=0, scalars=0, max_error=0.)
    for p, q in degrees:
        rows = list(samples(rng, args.per_pair))
        data = f'{p} {q} {len(rows)}\n' + ''.join(f'{u} {v} {k}\n' for u, v, k in rows)
        native = evaluate(args.native, data, len(rows))
        reference = evaluate(args.smlib, data, len(rows))
        stats = dict(unequal=0, max_error=0.)
        times = [[], []]
        for uv, (a, actual), (b, expected) in zip(rows, native, reference, strict=True):
            if not all(map(math.isfinite, actual + expected)):
                raise ValueError((p, q, uv, actual, expected))
            result['probes'] += 1
            result['scalars'] += len(actual)
            pack = struct.Struct(f'>{len(actual)}d').pack
            if pack(*actual) != pack(*expected):
                stats['unequal'] += 1
                diff = max(abs(x-y) for x, y in zip(actual, expected))
                if 'witness' not in stats or diff > stats['max_error']:
                    stats.update(max_error=diff, witness=dict(uv=uv, actual=actual, expected=expected))
            else:
                times[uv[2]-1].append((a, b))
        result['unequal'] += stats['unequal']
        result['max_error'] = max(result['max_error'], stats['max_error'])
        stats['matched_median_ns'] = [
            dict(samples=len(ts), native=median(a for a, _ in ts), smlib=median(b for _, b in ts))
            if ts else None for ts in times]
        result['pairs'][f'{p}x{q}'] = stats
    args.output.write_text(json.dumps(result, indent=2, allow_nan=False)+'\n')
    print({k: v for k, v in result.items() if k != 'pairs'})
    if result['unequal']:
        raise SystemExit(1)


if __name__ == '__main__':
    main()
