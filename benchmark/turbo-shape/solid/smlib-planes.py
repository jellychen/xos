"""Replay identical weighted patches on the native kernel and NVIDIA SmPlane."""

import argparse
from collections import Counter
import hashlib
import json
import math
from pathlib import Path
import random
import statistics
import struct
import subprocess

REFERENCE = 'NVIDIA USD BRep 3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5'
KINDS = ('bilinear', 'tilted', 'reverse', 'shifted', 'cubic', 'high', 'nonuniform', 'repeated',
         'far', 'small', 'constant-weight', 'rational', 'shear', 'twist', 'bubble', 'fold')
OUTPUT = struct.Struct('=20d')


def axis(rng, kind):
    degree = {'cubic': 3, 'high': rng.randint(4, 9), 'nonuniform': 3, 'repeated': 3,
              'bubble': 4, 'fold': 2, 'rational': 2}.get(kind, 1)
    lo, hi = rng.choice([(-5., 9.), (-.01, .123), (80., 360.), (-10., -1.)]) if kind in (
        'shifted', 'nonuniform', 'cubic', 'high', 'constant-weight') else (0., 1.)
    inside = []
    if kind == 'nonuniform':
        inside = sorted(rng.uniform(lo, hi) for _ in range(4))
    if kind == 'repeated':
        inside = [.2, .45, .45, .56, .56, .8]
    knots = [lo] * (degree + 1) + inside + [hi] * (degree + 1)
    count = len(knots) - degree - 1
    values = [(sum(knots[i+1:i+1+degree]) / degree - lo) / (hi - lo) for i in range(count)]
    return degree, knots, values


def patch(rng, kind):
    pu, u, columns = axis(rng, kind)
    pv, v, rows = axis(rng, kind)
    width, height = len(columns), len(rows)
    size = 1.e-4 if kind == 'small' else 1.
    extent = 1.e8 if kind == 'far' else 10. * size
    origin = [rng.uniform(-extent, extent) for _ in range(3)]
    a, b = (rng.uniform(.1, 20.) * size for _ in range(2))
    t = 0. if kind == 'bilinear' else rng.uniform(-math.pi, math.pi)
    r = 0. if kind == 'bilinear' else rng.uniform(-1.5, 1.5)
    x = (math.cos(t), math.sin(t), 0.)
    y = (-math.sin(t) * math.cos(r), math.cos(t) * math.cos(r), math.sin(r))
    z = (math.sin(t) * math.sin(r), -math.cos(t) * math.sin(r), math.cos(r))
    if kind == 'reverse':
        b = -b
    weight = rng.uniform(.1, 4.) if kind == 'constant-weight' else 1.
    scale = rng.choice([0., .01, 1., 10., 100.]) if kind in ('twist', 'shear') else 1.
    error = 10. ** rng.uniform(-10., -2.)
    controls = []
    for j, f in enumerate(rows):
        for i, g in enumerate(columns):
            du = a * g + (error * b * f if kind == 'shear' else 0.)
            dv = b * f
            if kind == 'fold' and i == 1:
                du = 2. * a
            dz = error * f * g if kind == 'twist' else 0.
            if kind == 'bubble' and i == j == 2:
                dz = error
            w = rng.uniform(.25, 3.) if kind == 'rational' else weight
            controls.extend(w * (origin[k] + du * x[k] + dv * y[k] + dz * z[k]) for k in range(3))
            controls.append(w)
    values = u + v + [scale, rng.choice([0., 1.e-12, 1.e-9, 1.e-7, 1.e-5])] + controls
    return struct.pack(f'=IIII{len(values)}d', pu, pv, width, height, *values)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('native', 'smlib', 'report'):
        parser.add_argument(name, type=Path)
    parser.add_argument('--seed', type=int, default=64702)
    parser.add_argument('--count', type=int, default=4096)
    parser.add_argument('--timing', type=Path)
    args = parser.parse_args()
    if args.count < len(KINDS):
        parser.error('need all patch families')
    rng = random.Random(args.seed)
    totals = {name: Counter() for name in KINDS}
    hashes = {name: hashlib.sha256() for name in ('input', 'native', 'smlib')}
    examples = []
    programs = dict(native=args.native, smlib=args.smlib)

    def run(name):
        result = subprocess.run([programs[name]], input=source, capture_output=True,
                                check=True, timeout=120)
        if len(result.stdout) != len(batch) * OUTPUT.size:
            raise ValueError((name, len(result.stdout), result.stderr[-400:]))
        return result.stdout, int(result.stderr.strip().splitlines()[-1])

    for first in range(0, args.count, 4096):
        batch = [KINDS[i % len(KINDS)] for i in range(first, min(first + 4096, args.count))]
        source = b''.join(patch(rng, kind) for kind in batch)
        hashes['input'].update(source)
        data = {key: run(key)[0] for key in programs}
        for key, raw in data.items():
            hashes[key].update(raw)
        for index, kind in enumerate(batch):
            offset = index * OUTPUT.size
            a, b = (raw[offset:offset + OUTPUT.size] for raw in data.values())
            native, ref = OUTPUT.unpack(a), OUTPUT.unpack(b)
            totals[kind].update(patches=1, planes=int(ref[0]), planar=int(ref[12]),
                                differences=int(a != b))
            if a != b and len(examples) < 8:
                changed = [(k, native[k], ref[k]) for k in range(20)
                           if a[8*k:8*k+8] != b[8*k:8*k+8]]
                examples.append((first + index, kind, changed))
        if args.timing and not first:
            times = {key: [] for key in programs}
            for i in range(10):
                for key in list(programs)[::1 if i % 2 == 0 else -1]:
                    raw, elapsed = run(key)
                    if raw != data[key]:
                        raise ValueError('non-reproducible output')
                    times[key].append(elapsed)
            medians = {key: statistics.median(t) for key, t in times.items()}
            timing = dict(patches=len(batch), rounds_ns=times, median_ns=medians,
                          ratio=medians['smlib'] / medians['native'])
            args.timing.write_text(json.dumps(timing, indent=2) + '\n')
    counts = sum(totals.values(), Counter())
    report = dict(reference=REFERENCE, count=args.count, seed=args.seed, groups=totals,
                  totals=dict(patches=args.count, planes=counts['planes'],
                              planar=counts['planar'], differences=counts['differences']),
                  examples=examples, sha256={k: h.hexdigest() for k, h in hashes.items()})
    args.report.write_text(json.dumps(report, indent=2, allow_nan=False) + '\n')
    print(report['totals'])
    if examples:
        print(examples[:2])
        raise SystemExit(1)


if __name__ == '__main__':
    main()
