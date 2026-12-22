"""Compare bounded wall and edge picks with SMLib, SolidCore and analytic primitives."""

import argparse
from collections import Counter
from hashlib import sha256
import json
import math
from pathlib import Path
import random
import struct
import subprocess


def cases(count, seed):
    rng = random.Random(seed)
    for i in range(count):
        origin = [rng.randrange(-4000, 4001) / 16 for _ in range(3)]
        size = [rng.randrange(16, 257) / 16 for _ in range(3)]
        shift = [rng.randrange(-12, 13) * d / 4 for d in size]
        if i % 10 == 0:
            shift = [0., 0., 0.]
        yield (0, *origin, *size, *shift, 0., 0., 0.)
        yield (1, *origin, size[0], size[0], size[2], 1., 0., 0., 0., 1., 0.)
        z = rng.uniform(-1., 1.)
        r = math.sqrt(1. - z*z)
        a, b = rng.uniform(-math.pi, math.pi), rng.uniform(-math.pi, math.pi)
        u, v = math.cos(a), math.sin(a)
        c, s = math.cos(b), math.sin(b)
        x, y, h = (rng.uniform(1., 30.) for _ in range(3))
        if abs(x-y) < .1:
            y += .2
        yield (2, *origin, x, y, h, c*z*u-s*v, c*z*v+s*u, -c*r, -s*z*u-c*v, -s*z*v+c*u, s*r)


def box_distances(case):
    _, x, y, z, a, b, h, dx, dy, dz, *_ = case
    base, size, shift = (x, y, z), (a, b, h), (dx, dy, dz)
    low = [o+d for o, d in zip(base, shift)]
    high = [l+d for l, d in zip(low, size)]
    for i in range(8):
        for axis in (1, 2, 4):
            if i & axis:
                continue
            mid = [o + d * (.5 if 1 << j == axis else float(bool(i & (1 << j))))
                   for j, (o, d) in enumerate(zip(base, size))]
            gaps = [max(l-p, p-u) for l, u, p in zip(low, high, mid)]
            d = -max(gaps) if max(gaps) <= 0. else math.hypot(*(max(g, 0.) for g in gaps))
            yield (1 << i) | (1 << (i | axis)), d


def run(exe, rows):
    data = ''.join(' '.join(map(str, case))+'\n' for case in rows)
    proc = subprocess.run([exe], input=data, text=True, stdout=subprocess.PIPE)
    lines = proc.stdout.splitlines()
    if proc.returncode or len(lines) != len(rows):
        raise RuntimeError((exe, proc.returncode, len(lines), rows[len(lines):len(lines)+1]))
    return lines


def check(args):
    inputs = list(cases(args.count, args.seed))
    hashes = {k: sha256() for k in ('input', 'local', 'smlib', 'solidcore')}
    peaks, bits, failures = Counter(), Counter(), Counter()
    examples = {}

    def record(key, error, tol, i):
        peaks[key] = max(peaks[key], error)
        if not error <= tol:
            failures[key] += 1
            examples.setdefault(key, i)

    for start in range(0, len(inputs), 384):
        batch = inputs[start:start+384]
        native = run(args.local, batch)
        rust = iter(run(args.rust, [row for row in batch if row[0] != 2]))
        nv = iter(run(args.nv, [row for row in batch if row[0] != 1]))
        for i, (case, line) in enumerate(zip(batch, native), start):
            kind = case[0]
            hashes['input'].update(struct.pack('<13d', *case))
            local = list(map(float, line.split()))
            ref = list(map(float, next(nv if kind == 2 else rust).split()))
            if (len(local), len(ref)) != ((24, 24), (10, 10), (22, 7))[kind] or not all(map(math.isfinite, local + ref)):
                raise ValueError((i, local, ref))
            for label, values in [('local', local), ('smlib' if kind == 2 else 'solidcore', ref)]:
                hashes[label].update(struct.pack(f'<{len(values)}d', *values))

            if kind == 0:
                nvidia = list(map(float, next(nv).split()))
                if len(nvidia) != 24 or not all(map(math.isfinite, nvidia)):
                    raise ValueError((i, nvidia))
                hashes['smlib'].update(struct.pack('<24d', *nvidia))
                for j, (mask, distance) in enumerate(sorted(box_distances(case))):
                    if mask != local[2*j] or mask != ref[2*j] or mask != nvidia[2*j]:
                        raise ValueError('box edge mapping')
                    a, b = local[2*j+1], ref[2*j+1]
                    if struct.pack('<d', a) != struct.pack('<d', b):
                        bits['edge_middle'] += 1
                    c = nvidia[2*j+1]
                    if struct.pack('<d', a) != struct.pack('<d', c):
                        bits['smlib_middle'] += 1
                        examples.setdefault('smlib_middle', i)
                    record('smlib_middle', abs(a-c), 1.e-10, i)
                    record('edge_middle', abs(a-b), 1.e-10, i)
                    record('analytic_edge', max(abs(a-distance), abs(b-distance), abs(c-distance)), 1.e-10, i)
            elif kind == 1:
                for j in (0, 5):
                    expected = [1., case[4], case[3], case[3]+case[6], 0.]
                    a, b = local[j:j+5], ref[j:j+5]
                    if struct.pack('<5d', *a) != struct.pack('<5d', *b):
                        bits['cylinder_end'] += 1
                    record('cylinder_end', math.dist(a,b), 1.e-10, i)
                    record('analytic_cylinder', max(math.dist(a, expected), math.dist(b, expected)), 1.e-10, i)
            else:
                _, x, y, z, r0, r1, h, *frame = case
                u, v = frame[:3], frame[3:]
                n = [u[k-2]*v[k-1]-u[k-1]*v[k-2] for k in range(3)]
                axis = [math.copysign(1.,r1-r0)*p for p in n]
                apex = [o - d*h*r0/(r1-r0) for o, d in zip((x,y,z),n)]
                r, s = sorted((r0,r1))
                expect = [math.atan2(s-r,h), s, r*h/(s-r), s*h/(s-r), 0.]
                for j in (0, 11):
                    a = local[j:j+11]
                    if struct.pack('<7d', *a[:7]) != struct.pack('<7d', *ref):
                        bits['cone'] += 1
                        examples.setdefault('cone_bits', i)
                    record('cone', math.dist(a[:7], ref), 1.e-10, i)
                    record('analytic_apex', math.dist(a[:3], apex), 1.e-9, i)
                    record('analytic_axis', math.dist(a[3:6], axis), 1.e-12, i)
                    record('analytic_extent', math.dist(a[6:], expect), 1.e-9, i)
    report = dict(smlib='3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5',
                  solidcraft='2e34587e1c246dbce92b509ae07a7022344798c8',
                  seed=args.seed, bodies=len(inputs), box_edges=12*args.count,
                  cylinder_ends=2*args.count, cone_faces=2*args.count,
                  bit_differences=bits, outside=failures, maximum=peaks, examples=examples,
                  sha256={k: h.hexdigest() for k, h in hashes.items()})
    args.output.write_text(json.dumps(report, indent=2)+'\n')
    print(bits, failures, peaks, examples)
    return bool(failures or bits)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ('local', 'nv', 'rust', 'output'):
        parser.add_argument(key, type=Path)
    parser.add_argument('--count', type=int, default=2048)
    parser.add_argument('--seed', type=int, default=69353)
    args = parser.parse_args()
    if args.count <= 0:
        parser.error('a positive count is required')
    raise SystemExit(check(args))
