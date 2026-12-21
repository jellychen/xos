"""Compare constant U and V sections with the original rectangular derivative evaluator."""

import argparse
from collections import Counter
import hashlib
import json
import math
from pathlib import Path
import random
from statistics import median
import struct
import subprocess


REFERENCE = 'NVIDIA USD BRep 3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5'
DEGREES = [(p, p) for p in range(1, 17)] + [(1, 3), (2, 5), (7, 2), (16, 1)]
RECORD = struct.Struct('<9d')


def positions(rng, axis, count):
    knots = (0., .25, .5, .75, 1., math.nextafter(.5, 0.), math.nextafter(.5, 1.))
    for i in range(count):
        varying = rng.choice(knots) if i % 5 == 0 else rng.random()
        fixed = (0., 1., .5, rng.random())[i % 4]
        yield (varying, fixed) if axis else (fixed, varying)


def evaluate(exe, mode, data, count):
    lines = subprocess.check_output([exe, mode], input=data, text=True).splitlines()
    if len(lines) != count:
        raise ValueError((mode, len(lines), count))
    for line in lines:
        ns, *values = line.split()
        values = tuple(map(float, values))
        if len(values) != 9 or not all(map(math.isfinite, values)):
            raise ValueError(line)
        yield int(ns), RECORD.pack(*values)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('native', 'smlib', 'output'):
        parser.add_argument(name, type=Path)
    parser.add_argument('--per-pair', type=int, default=2500)
    parser.add_argument('--seed', type=int, default=55801)
    parser.add_argument('--timing', type=Path)
    args = parser.parse_args()
    if args.per_pair < 20 or args.per_pair % 4:
        parser.error('use a multiple of four of at least 20')
    rng = random.Random(args.seed)
    counts = Counter()
    samples = {}
    hashes = {name: hashlib.sha256() for name in ('input', 'native', 'smlib')}
    times = {}
    for axis, mode in enumerate(('--iso-u', '--iso-v')):
        for p, q in DEGREES:
            rows = list(positions(rng, axis, args.per_pair))
            data = f'{p} {q} {len(rows)}\n' + ''.join(f'{u} {v} 1\n' for u, v in rows)
            hashes['input'].update(mode.encode()+data.encode())
            native = evaluate(args.native, mode, data, len(rows))
            original = evaluate(args.smlib, mode, data, len(rows))
            for uv, (t, x), (s, y) in zip(rows, native, original, strict=True):
                group = 'boundary' if uv[axis] in (0., 1.) else 'interior'
                hashes['native'].update(x)
                hashes['smlib'].update(y)
                counts[group] += 1
                if x != y:
                    counts[group+'_diff'] += 1
                    samples.setdefault(group, [axis, p, q, uv, RECORD.unpack(x), RECORD.unpack(y)])
                else:
                    times.setdefault(group, []).append((t, s))
    report = dict(reference=REFERENCE, seed=args.seed, per_pair=args.per_pair, totals=counts,
                  examples=samples, sha256={k: v.hexdigest() for k, v in hashes.items()})
    args.output.write_text(json.dumps(report, indent=2, allow_nan=False)+'\n')
    print(counts)
    if args.timing:
        costs = {k: dict(samples=len(pairs), native_ns=median(x for x, _ in pairs),
                         reference_ns=median(y for _, y in pairs)) for k, pairs in times.items()}
        args.timing.write_text(json.dumps(costs, indent=2)+'\n')
    if samples:
        raise SystemExit('isoparametric derivative mismatch')


if __name__ == '__main__':
    main()
