"""Compare bounded solves with SolidCore and a loop over NVIDIA SmBSplineSurface."""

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

KINDS = ('plane', 'roof', 'saddle', 'rational', 'repeated', 'shifted', 'cylinder',
         'reversed', 'collapsed', 'fold', 'nonuniform', 'cubic', 'thin', 'zero-u', 'zero-v', 'nearby', 'metric')
ROW = struct.Struct('<9d')


def fixture(rng, kind):
    wall = kind in ('cylinder', 'reversed')
    p = 1 if kind in ('plane', 'collapsed', 'thin', 'metric') else 3 if kind in (
        'nonuniform', 'repeated', 'cubic', 'nearby') else 2
    q = 1 if wall else p
    start, end = (-12., 40.) if kind == 'shifted' else (0., 1.)
    inside = [.3, .4, .4, .8] if kind == 'repeated' else (
        sorted(rng.uniform(.001, .999) for _ in range(4)) if kind == 'nonuniform' else [])
    u = [start] * (p+1) + inside + [end] * (p+1)
    v = [0.] * (q+1) + [1.] * (q+1)
    n, m = len(u)-p-1, q+1
    width, height, depth = (rng.uniform(.25, 12.) for _ in range(3))
    if kind == 'thin':
        height *= 1.e-7
    values = u + v + [-1. if wall else 0., width]
    for j in range(m):
        for i in range(n):
            a, b = i/(n-1), j/(m-1)
            x, y, z, w = width*a, height*b, 0., 1.
            if wall:
                k = 2-i if kind == 'reversed' else i
                x, y, z = width*float(k != 2), width*float(k != 0), height*b
                w = math.sqrt(.5) if k == 1 else 1.
            elif kind == 'collapsed':
                x = y = 0.
            elif kind == 'metric':
                x, y = a+b, 0.
            elif kind in ('zero-u', 'nearby'):
                x = width if i == p else 0.
            elif kind == 'zero-v':
                y = height if j == 0 else 0.
            elif kind == 'roof':
                z = depth if i == j == 1 else 0.
            elif kind == 'fold':
                x = 2.*width if i == 1 else x
                z = depth*a
            elif kind == 'saddle':
                z = depth*(2.*a-1.)*(2.*b-1.)
            elif kind not in ('plane', 'thin'):
                z = rng.uniform(-depth, depth)
                if kind == 'rational':
                    w = rng.uniform(.05, 5.)
            values.extend((w*x, w*y, w*z, w))
    expected = []
    for i in range(8):
        x, y, z = (size*rng.uniform(-.4, 1.4) for size in (width, height, depth))
        if i == 0 and kind == 'roof':
            x, y, z = width*.5, height*.5, depth*.25
        if i == 4:
            a, b = start, 1.
        elif i == 5:
            a, b = (.4 if inside else start), 0.
        else:
            a, b = rng.uniform(start-2., end+2.), rng.uniform(-1., 2.)
        values.extend((x, y, z, a, b))
        if kind in ('plane', 'thin'):
            expected.append((min(width, max(x, 0.)), min(height, max(y, 0.)), 0.))
    return struct.pack(f'<4I{len(values)}d', p, q, n, m, *values), expected


def run(exe, data, count):
    proc = subprocess.run([exe], input=data, capture_output=True, check=True)
    if len(proc.stdout) != count*8*ROW.size:
        raise ValueError(f'incomplete output from {exe}')
    return proc.stdout, int(proc.stderr or 0)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('native', 'smlib', 'rust', 'report'):
        parser.add_argument(name, type=Path)
    parser.add_argument('--count', type=int, default=2048)
    parser.add_argument('--seed', type=int, default=950814)
    parser.add_argument('--timing', type=Path)
    args = parser.parse_args()
    if args.count < len(KINDS):
        parser.error('need all patch kinds')
    rng = random.Random(args.seed)
    failures = []
    stats, status = Counter(), Counter()
    per_kind = {kind: Counter() for kind in KINDS}
    digests = {name: hashlib.sha256() for name in ('input', 'native', 'smlib', 'rust')}
    residual = 0.
    rust_error = 0.
    projected = {name: hashlib.sha256() for name in ('native', 'smlib', 'rust')}
    for offset in range(0, args.count, 1024):
        kinds = [KINDS[i % len(KINDS)] for i in range(offset, min(offset+1024, args.count))]
        batch, checks = zip(*(fixture(rng, kind) for kind in kinds))
        data = b''.join(batch)
        native, ref, rust = (run(exe, data, len(kinds))[0] for exe in (args.native, args.smlib, args.rust))
        for h, payload in zip(digests.values(), (data, native, ref, rust)):
            h.update(payload)
        for i, (a, b, c) in enumerate(zip(ROW.iter_unpack(native), ROW.iter_unpack(ref), ROW.iter_unpack(rust))):
            patch, query = divmod(i, 8)
            kind = kinds[patch]
            totals = per_kind[kind]
            totals['requests'] += 1
            status[int(a[0])] += 1
            pos = i*ROW.size
            for h, payload in zip(projected.values(), (native, ref, rust)):
                h.update(payload[pos:pos+64])
            if native[pos:pos+64] != ref[pos:pos+64]:
                totals['nvidia_composed_diff'] += 1
                if len(failures) < 3:
                    failures.append([offset+patch, query, kind, a, b])
            if native[pos:pos+64] != rust[pos:pos+64]:
                totals['rust_diff'] += 1
                if a[0] != c[0]:
                    totals['rust_status_diff'] += 1
                    if bool(a[0]) != bool(c[0]):
                        totals['rust_acceptance_diff'] += 1
                elif not a[0]:
                    distance = math.dist(a[4:7], c[4:7])
                    rust_error = max(rust_error, distance)
                    if distance > 1.e-9:
                        totals['rust_position_diff_over_1e-9'] += 1
            if kind in ('cylinder', 'reversed') and query == 0:
                totals['label_checks'] += 1
                if a[8] != c[8] or a[8] != float(kind == 'reversed'):
                    totals['label_errors'] += 1
            if checks[patch]:
                totals['analytic_checks'] += 1
                error = math.dist(a[4:7], checks[patch][query])
                residual = max(residual, error)
                if a[0] != 0. or error > 1.e-12:
                    totals['analytic_errors'] += 1
            if (kind == 'collapsed' and a[0] != 4.) or (kind == 'metric' and a[0] != 2.):
                totals['metric_errors'] += 1
    for row in per_kind.values():
        stats.update(row)
    summary = dict(reference='NVIDIA USD BRep 3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5',
                   solidcraft='2e34587e1c246dbce92b509ae07a7022344798c8',
                   projection_sha256={k: h.hexdigest() for k, h in projected.items()},
                   max_rust_position_error=rust_error, count=args.count, seed=args.seed, totals=stats, status=status,
                   max_plane_error=residual, per_kind=per_kind, examples=failures,
                   sha256={k: h.hexdigest() for k, h in digests.items()})
    print(stats, status, residual)
    args.report.write_text(json.dumps(summary, indent=2)+'\n')
    if any(stats[key] for key in ('nvidia_composed_diff', 'label_errors', 'analytic_errors', 'metric_errors')):
        raise SystemExit('projection regression')
    if args.timing:
        timings = {'native': [], 'smlib_composed': []}
        for _ in range(11):
            timings['native'].append(run(args.native, data, len(kinds))[1])
            timings['smlib_composed'].append(run(args.smlib, data, len(kinds))[1])
        medians = {name: statistics.median(times) for name, times in timings.items()}
        timing = dict(seed=args.seed, first_patch=offset, requests=len(kinds)*8,
                      rounds_ns=timings, median_ns=medians,
                      ratio=medians['smlib_composed']/medians['native'])
        args.timing.write_text(json.dumps(timing, indent=2)+'\n')


if __name__ == '__main__':
    main()
