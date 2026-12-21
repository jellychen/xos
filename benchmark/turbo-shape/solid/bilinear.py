"""Compare four-control point evaluations byte for byte with the original N_SrfEvalPt."""

import argparse
import hashlib
import json
import math
from pathlib import Path
import random
import statistics
import struct
import subprocess

REFERENCE = 'NVIDIA USD BRep 3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5'


def patch(rng, i):
    spans = [(0., 1.), (-.2, .7), (-3., 8.), (100., 101.), (0., 1.e-14), (1.e9, 1.e9 + .01)]
    u0, u1 = rng.choice(spans)
    v0, v1 = rng.choice(spans)
    values = [u0, u0, u1, u1, v0, v0, v1, v1, 0., 0.]
    for _ in range(4):
        w = 1. if i % 3 == 0 else 10. ** rng.uniform(-3., 3.)
        scale = (1.e-6, 1., 1.e6, 1.e10)[i % 4]
        values.extend(w * scale * rng.uniform(-1., 1.) for _ in range(3))
        values.append(w)
    values.extend((u0, v0, u0, v1, u1, v0, u1, v1, math.nextafter(u0, u1),
                   math.nextafter(v1, v0), math.nextafter(u1, u0), math.nextafter(v0, v1)))
    for _ in range(10):
        values.extend((rng.uniform(u0, u1), rng.uniform(v0, v1)))
    return struct.pack('=4I58d', 1, 1, 2, 2, *values)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('native', 'smlib', 'report'):
        parser.add_argument(name, type=Path)
    parser.add_argument('--count', type=int, default=100000)
    parser.add_argument('--seed', type=int, default=602117)
    parser.add_argument('--before', type=Path)
    parser.add_argument('--timing', type=Path)
    args = parser.parse_args()
    if args.count <= 0:
        parser.error('need a positive patch count')
    programs = dict(native=args.native, smlib=args.smlib)
    if args.before:
        programs['before'] = args.before
    rng = random.Random(args.seed)
    hashes = {name: hashlib.sha256() for name in ['input', *programs]}

    def run(name):
        proc = subprocess.run([programs[name], '--points'], input=source, capture_output=True,
                              check=True, timeout=120)
        if len(proc.stdout) != count * 16 * 24:
            raise ValueError((name, proc.stderr[-200:]))
        return proc.stdout, int(proc.stderr.strip().splitlines()[-1])

    for start in range(0, args.count, 4096):
        count = min(args.count - start, 4096)
        source = b''.join(patch(rng, i) for i in range(start, start + count))
        hashes['input'].update(source)
        data = {name: run(name)[0] for name in programs}
        for name, raw in data.items():
            hashes[name].update(raw)
            if raw != data['smlib']:
                index = next(i for i, (a, b) in enumerate(zip(raw, data['smlib'])) if a != b)
                lo = index // 24 * 24
                raise ValueError((name, start + index // 384, index // 24 % 16,
                                  struct.unpack_from('=3d', raw, lo),
                                  struct.unpack_from('=3d', data['smlib'], lo)))
        if start == 0 and args.timing:
            times = {key: [] for key in programs}
            for i in range(12):
                order = list(programs)
                offset = i % len(order)
                for key in order[offset:] + order[:offset]:
                    raw, elapsed = run(key)
                    if raw != data[key]:
                        raise ValueError('non-reproducible output')
                    times[key].append(elapsed)
            medians = {key: statistics.median(t) for key, t in times.items()}
            timing = dict(points=count * 16, rounds_ns=times, median_ns=medians,
                          ratio=medians['smlib'] / medians['native'])
            args.timing.write_text(json.dumps(timing, indent=2) + '\n')
    report = dict(reference=REFERENCE, count=args.count, seed=args.seed, points=args.count * 16,
                  sha256={k: h.hexdigest() for k, h in hashes.items() if k != 'before'})
    args.report.write_text(json.dumps(report, indent=2) + '\n')
    print(report)


if __name__ == '__main__':
    main()
