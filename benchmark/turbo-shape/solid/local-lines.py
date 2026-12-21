"""Compare bounded point projection or local TUV refinement and deviation for the same bounded roof and initial guesses."""

import argparse
from collections import Counter
import hashlib
import json
import math
from pathlib import Path
import random
import runpy
import struct
import subprocess


def evaluate(binary, data, count, mode):
    result = subprocess.run([binary, mode], input=data, text=True, capture_output=True,
                            check=True)
    lines = result.stdout.splitlines()
    if len(lines) != count:
        raise ValueError((binary, len(lines), count))
    for i, line in enumerate(lines):
        key, *fields = line.split()
        values = list(map(float, fields))
        if int(key) != i or len(values) not in (0, 3 if mode == '--point-local' else 4) or not all(map(math.isfinite, values)):
            raise ValueError((binary, line))
        yield values


def point_sample(rng, i):
    u, v, a, b, c, d = (rng.random() for _ in range(6))
    low, high = (0., 0.), (1., 1.)
    seed = (a, b)
    x, y, z = 4*u, 3*v, 2+8*u*(1-u)*v*(1-v)
    kind = ('exact', 'offset', 'far', 'outside', 'edge', 'corner', 'subdomain',
            'narrow', 'cell', 'clamped')[i % 10]
    if kind == 'offset':
        z += (c-.5)*1.e-5
    elif kind == 'far':
        z += (c-.5)*15
    elif kind == 'outside':
        x, y, z = 10*u-3, 9*v-3, 5*c
    elif kind == 'edge':
        x, z = (4. if c > .5 else 0.), 2.
    elif kind == 'corner':
        x, y, z = round(u)*4., round(v)*3., 2.
    elif kind == 'subdomain':
        low, high = (.5*c, .5*d), (.5+.5*a, .5+.5*b)
        seed = (.5, .5)
    elif kind == 'narrow':
        low, high = (u-1.1e-12, .25), (u+1.1e-12, .75)
        seed = (u, .5)
    elif kind == 'cell':
        seed = ((int(u*4)+.5)*.25, (int(v*2)+.5)*.5)
        x, z = round(u*4)+4.e-5, z+(d-.5)*1.e-4
    elif kind == 'clamped':
        seed = (4*a-1.5, 4*b-1.5)
    return kind, (x, y, z, *seed, *low, *high)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ('native', 'smlib', 'output'):
        parser.add_argument(key, type=Path)
    parser.add_argument('--count', type=int, default=100000)
    group = parser.add_mutually_exclusive_group()
    group.add_argument('--point', action='store_true', help='Minimize distance to a bounded patch')
    group.add_argument('--projected', action='store_true', help='Try the tangent plane seeds up to the first local hit')
    args = parser.parse_args()
    mode = '--line-projected' if args.projected else '--line-local'
    if args.point:
        mode = '--point-local'
    sample = runpy.run_path(str(Path(__file__).with_name('surface-lines.py')))['sample']
    rng = random.Random(37269)
    rows, names = [], []
    for i in range(args.count):
        if args.point:
            name, fields = point_sample(rng, i)
            names.append(name)
            rows.append(' '.join(map(str, (i, *fields)))+'\n')
            continue
        name, line, hits = sample(rng, i)
        names.append(name)
        size = math.hypot(*line[3:])
        direction = tuple(x/size for x in line[3:])
        seed = (0., .5, .5)
        if hits and i % 3 != 1:
            t, *_, u, v = hits[0]
            seed = (t+.01, min(1., max(0., u+.005)), min(1., max(0., v-.005)))
        rows.append(' '.join(map(str, (i, *line[:3], *direction, *seed)))+'\n')
    data = ''.join(rows)
    expected = evaluate(args.smlib, data, args.count, mode)
    actual = evaluate(args.native, data, args.count, mode)
    digest = hashlib.sha256()
    counts, different, witnesses = Counter(), Counter(), {}
    for i, (a, b) in enumerate(zip(expected, actual, strict=True)):
        left, right = (struct.pack('<B'+'d'*len(x), len(x), *x) for x in (a, b))
        digest.update(left)
        counts['hit' if a else 'miss'] += 1
        if left != right:
            category = 'uv' if args.point else 'tuv'
            if len(a) != len(b):
                category = 'status'
            elif left[:-8] == right[:-8]:
                category = 'deviation'
            different[category] += 1
            witnesses.setdefault(names[i], dict(index=i, input=rows[i].strip(), smlib=a, native=b))
    result = dict(reference='NVIDIA USD BRep 3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5',
                  method='SmSurface::LocalPointSolve' if args.point else 'SmSurface::LocalCurveIntersect',
                  mode=mode, seed=37269, count=args.count,
                  categories=Counter(names), counts=counts, different=different, witnesses=witnesses,
                  sha256=digest.hexdigest())
    args.output.write_text(json.dumps(result, indent=2, allow_nan=False)+'\n')
    print(counts, different)
    if different or (args.point and counts['miss']):
        raise SystemExit(1)


if __name__ == '__main__':
    main()
