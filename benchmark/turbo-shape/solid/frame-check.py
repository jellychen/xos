"""Compare SMLib direction normalization, frame handedness and singular fallback axes."""

import argparse
from collections import Counter
from hashlib import sha256
import json
import math
from pathlib import Path
import random
import struct
import subprocess


def generate(rng, i):
    def vector():
        return tuple(rng.uniform(-1., 1.) for _ in range(3))

    group = i % 10
    x, y = vector(), vector()
    if group == 0:
        return 'zero', (0., 0., 0.), y, True
    if group == 1:
        k = (i//10) % 3
        return 'threshold', ((math.nextafter(1.e-12, 0.), 1.e-12, math.nextafter(1.e-12, 1.))[k], 0., 0.), y, True
    if group == 2:
        return 'parallel', x, x, True
    if group == 3:
        return 'antiparallel', x, tuple(-v for v in x), True
    if group == 4:
        return 'almost_parallel', x, tuple(a+1.e-12*b for a, b in zip(x, y)), True
    if group == 5:
        return 'no_reference', x, y, False
    if group == 6:
        angle = rng.uniform(-1.5e-12, 1.5e-12)
        return 'fallback_z', (angle, 1., 0.), y, False
    if group == 7:
        return 'fallback_y', x, (0., 0., 0.), True
    if group == 8:
        scale = 10.**rng.uniform(-14., 70.)
        return 'scaled', tuple(scale*v for v in x), y, True
    return 'general', x, y, True


def compare(args):
    rng = random.Random(args.seed)
    statuses = Counter()
    differences = Counter()
    hashes = {name: sha256() for name in ('input', 'native', 'smlib')}
    peak = axes_peak = 0.
    axes_invalid = Counter()
    record = struct.Struct('=21d')
    worst = None
    invalid = Counter()
    for start in range(0, args.count, 1024):
        records = [generate(rng, i) for i in range(start, min(start+1024, args.count))]
        batch = b''.join(struct.pack('=7d', *x, *y, supplied) for _, x, y, supplied in records)
        hashes['input'].update(batch)
        outputs = []
        for name, app in [('native', args.local), ('smlib', args.nv)]:
            data = subprocess.check_output([app], input=batch)
            if len(data) != record.size*len(records):
                raise ValueError('truncated frame comparison')
            hashes[name].update(data)
            outputs.append(data)
        for i, (group, direction, _, _) in enumerate(records):
            a, b = (data[record.size*i:record.size*(i+1)] for data in outputs)
            if a[:32] != b[:32]:
                differences['unit_'+group] += 1
            if a[112:] != b[112:]:
                differences['axes_'+group] += 1
            if a[32:112] != b[32:112]:
                differences['frame_'+group] += 1
            unit, x, y, z, frame, *coords = record.unpack(a)
            if not all(map(math.isfinite, (x, y, z, *coords))):
                raise ValueError('nonfinite output')
            valid = sum(v*v for v in direction) >= 1.e-24
            if frame != valid or unit != valid:
                invalid['status'] += 1
            statuses['accepted' if frame else 'rejected'] += 1
            accepted, first, second = coords[9], coords[10:13], coords[13:]
            if accepted != valid:
                axes_invalid['status'] += 1
            if accepted:
                normal = [first[j-2]*second[j-1]-first[j-1]*second[j-2] for j in range(3)]
                axes_error = max(abs(math.hypot(*first)-1.), abs(math.hypot(*second)-1.),
                                 abs(math.hypot(*normal)-1.), math.dist(first, (x, y, z)),
                                 abs(math.fsum(a*b for a, b in zip(first, second))))
                axes_peak = max(axes_peak, axes_error)
                if axes_error > 1.e-12:
                    axes_invalid[group] += 1
            if not frame:
                if (x, y, z) != (0., 0., 1.):
                    invalid['fallback'] += 1
                continue
            u, v, w = coords[:3], coords[3:6], coords[6:9]
            cross = [u[j-2]*v[j-1]-u[j-1]*v[j-2] for j in range(3)]
            error = max(abs(math.hypot(*u)-1.), abs(math.hypot(*v)-1.), abs(math.hypot(*w)-1.),
                        math.dist(u, (x, y, z)), math.dist(cross, w))
            if error > peak:
                peak, worst = error, start+i
            if error > 1.e-12:
                invalid[group] += 1
    result = dict(reference='NVIDIA USD BRep 3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5',
                  seed=args.seed, count=args.count, statuses=statuses, differences=differences,
                  axes_failures=axes_invalid, maximum_axes_error=axes_peak,
                  geometric_failures=invalid, maximum_frame_error=peak, worst=worst,
                  sha256={k: h.hexdigest() for k, h in hashes.items()})
    args.output.write_text(json.dumps(result, indent=2)+'\n')
    print(statuses, differences, invalid, peak, axes_invalid, axes_peak)
    return bool(differences or invalid or axes_invalid)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('local', 'nv', 'output'):
        parser.add_argument(name, type=Path)
    parser.add_argument('--seed', type=int, default=334865)
    parser.add_argument('--count', type=int, default=100000)
    args = parser.parse_args()
    if args.count <= 0:
        parser.error('a positive count is required')
    raise SystemExit(compare(args))
