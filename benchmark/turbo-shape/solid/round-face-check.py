"""Compare both circular caps independently and replay SMLib trims in the local integrator."""

import argparse
from collections import Counter
from hashlib import sha256
import json
import math
from pathlib import Path
import random
import struct
import subprocess


def cross(a, b):
    return (a[1]*b[2]-a[2]*b[1], a[2]*b[0]-a[0]*b[2], a[0]*b[1]-a[1]*b[0])


def direction(frame):
    if not frame:
        return (0., 0., 1.)
    n = cross(frame[:3], frame[3:])
    length = math.hypot(*n)
    return tuple(v/length for v in n)


def upper_cap(n, axis):
    if min(math.dist(n, axis), math.dist(n, [-v for v in axis])) > 1.e-8:
        raise ValueError('invalid cap orientation')
    return sum(a*b for a, b in zip(n, axis, strict=True)) > 0.


def rotated_frame(rng):
    """Sample a direction on the sphere and an independent seam angle."""
    z = rng.uniform(-1., 1.)
    r = math.sqrt(1.-z*z)
    a, b = rng.uniform(-math.pi, math.pi), rng.uniform(-math.pi, math.pi)
    x, y = math.cos(a), math.sin(a)
    c, s = math.cos(b), math.sin(b)
    return (c*z*x-s*y, c*z*y+s*x, -c*r, -s*z*x-c*y, -s*z*y+c*x, s*r)


def generate(seed, count, near=False, tilted=False):
    rng = random.Random(seed)
    for i in range(count):
        offset = (0., 100., 10000.)[(i // 2) % 3]
        origin = [rng.uniform(-offset, offset) for _ in range(3)]
        base, top, height = [2 ** rng.uniform(-2., 7.) for _ in range(3)]
        if tilted:
            yield (5 + i % 2, *origin, base, top if i % 2 else base, height, *rotated_frame(rng))
        elif near:
            angle = (.0005, .000999999, .001, .001000001, .0015)[(i // 2) % 5]
            slope = math.tan(math.radians(angle))
            yield (2, *origin, base, base+(-1 if i % 2 else 1)*height*slope, height)
        else:
            yield (1 + i % 2, *origin, base, top if i % 2 else base, height)


def values(row, width):
    data = tuple(map(float, row.split()))
    if len(data) != width or not all(map(math.isfinite, data)):
        raise ValueError('invalid measurement or chart')
    return data


def pair(rows, axis):
    caps = {}
    for row in rows:
        x, y, z, *measurement = values(row, 7)
        if measurement[0] <= 0.:
            raise ValueError('invalid cap normal or area')
        caps[upper_cap((x, y, z), axis)] = tuple(measurement)
    if len(caps) != 2:
        raise ValueError('missing or duplicate cap')
    return caps


def chart(row, axis):
    data = values(row, 61)
    if data[18:22] != (1., 2., 9., 1.):
        raise ValueError('expected one rational quadratic circle')
    return upper_cap(cross(data[3:6], data[6:9]), axis), data


def compare(args):
    if args.count < 2:
        raise ValueError('both primitive types are required')
    cases = list(generate(args.seed, args.count, args.near, args.tilted))
    hashes = {name: sha256() for name in ('input', 'uv', 'native', 'smlib', 'replay', 'local_chart', 'smlib_chart')}
    differences = Counter()
    outside = Counter()
    maximum = Counter()
    examples = {}

    def record(name, error, limit):
        maximum[name] = max(maximum[name], error)
        if error > limit:
            outside[name] += 1

    for start in range(0, args.count, 256):
        batch = cases[start:start+256]
        source = ''.join(' '.join(map(str, case))+'\n' for case in batch)
        hashes['input'].update(source.encode())
        local = subprocess.check_output([args.local, '--planes'], input=source, text=True).splitlines()
        ref = subprocess.check_output([args.nv, '--cap-uv'], input=source, text=True).splitlines()
        if len(local) != 2*len(batch) or len(ref) != 4*len(batch):
            raise ValueError('unexpected number of caps')
        charts = subprocess.check_output([args.local, '--round-uv'], input=source, text=True).splitlines()
        if len(charts) != len(local):
            raise ValueError('incomplete native charts')
        uv = ''.join(row+'\n' for row in ref[1::2])
        hashes['uv'].update(uv.encode())
        replay = subprocess.check_output([args.local, '--uv'], input=uv, text=True).splitlines()
        if len(replay) != len(local):
            raise ValueError('incomplete replay')
        for i, (kind, x, y, z, base, top, height, *frame) in enumerate(batch):
            axis = direction(frame)
            native = pair(local[2*i:2*i+2], axis)
            rows = ref[4*i:4*i+4:2]
            original = pair(rows, axis)
            local_charts = dict(chart(row, axis) for row in charts[2*i:2*i+2])
            if len(local_charts) != 2:
                raise ValueError('missing or duplicate chart')
            for j, row in enumerate(rows):
                upper = upper_cap(values(row, 7)[:3], axis)
                label = ('cylinder' if kind in (1, 5) else 'frustum') + ('_top' if upper else '_base')
                side, expected_chart = chart(ref[4*i+2*j+1], axis)
                if side != upper:
                    raise ValueError('SMLib chart does not match face normal')
                a = struct.pack('<61d', *local_charts[upper])
                b = struct.pack('<61d', *expected_chart)
                hashes['local_chart'].update(a)
                hashes['smlib_chart'].update(b)
                if a != b:
                    key = 'chart_'+label
                    differences[key] += 1
                    k = next(k for k in range(61) if a[8*k:8*k+8] != b[8*k:8*k+8])
                    examples.setdefault(key, dict(index=start+i, field=k,
                                                   actual=local_charts[upper][k], smlib=expected_chart[k]))
                area = math.pi * (top if upper else base)**2
                center = (x, y, z)
                if upper:
                    center = tuple(p+height*n for p, n in zip(center, axis, strict=True))
                expected = original[upper]
                samples = {'native': native[upper], 'smlib': expected,
                           'replay': values(replay[2*i+j], 4)}
                for name, sample in samples.items():
                    raw = struct.pack('<4d', *sample)
                    hashes[name].update(raw)
                    if raw != struct.pack('<4d', *expected):
                        key = name+'_'+label
                        differences[key] += 1
                        examples.setdefault(key, dict(index=start+i, actual=sample, smlib=expected))
                    record(name+'_area_relative', abs(sample[0]-area)/area, 1.e-8)
                    record(name+'_center', math.dist(sample[1:], center), 1.e-7)
                record('area_relative', abs(native[upper][0]-expected[0])/area, 1.e-8)
                record('center', math.dist(native[upper][1:], expected[1:]), 1.e-7)
    report = dict(reference='NVIDIA USD BRep 3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5',
                  seed=args.seed, bodies=args.count, caps=2*args.count, chart_fields=61,
                  bit_differences=differences, outside=outside, maximum=maximum, examples=examples,
                  sha256={name: h.hexdigest() for name, h in hashes.items()})
    if args.tilted:
        report['distribution'] = 'uniform rotation axis and seam angle'
    elif args.near:
        report['distribution'] = 'frustum slopes around the 0.001 degree arc-length threshold'
    args.output.write_text(json.dumps(report, indent=2)+'\n')
    print(report['caps'], differences, outside, maximum)
    return bool(differences or outside)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('local', 'nv', 'output'):
        parser.add_argument(name, type=Path)
    parser.add_argument('--seed', type=int, default=82773)
    modes = parser.add_mutually_exclusive_group()
    modes.add_argument('--tilted', action='store_true', help='rotate the frame and seam independently')
    modes.add_argument('--near', action='store_true', help='exercise shallow frustum slopes')
    parser.add_argument('--count', type=int, default=4096)
    raise SystemExit(compare(parser.parse_args()))
