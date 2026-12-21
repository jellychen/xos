"""Compare planar moments with the original SmFace integration and analytic caps."""

import argparse
from collections import Counter
from hashlib import sha256
import json
import math
from pathlib import Path
import random
import struct
import subprocess


def compare(args):
    rng = random.Random(args.seed)
    fixtures = []
    for i in range(args.count):
        offset = 0. if i % 2 else 1.e4
        origin = [rng.uniform(-offset, offset) for _ in range(3)]
        w, h, depth = [2 ** rng.uniform(-2, 7) for _ in range(3)]
        fixtures.append((i % 3, *origin, w, h, depth))
    rows = [' '.join(map(str, shape))+'\n' for shape in fixtures]
    source = ''.join(rows)
    target = ''.join(f'{i} 0 0 0 -1000 1 1 1 {line}' for i, line in enumerate(rows))
    local = subprocess.check_output([args.local], text=True, input=target).splitlines()
    original = subprocess.check_output([args.nv, '--uv'], text=True, input=source).splitlines()
    nv = original[::2]
    uv = ''.join(row+'\n' for row in original[1::2])
    replay = subprocess.check_output([args.local, '--uv'], text=True, input=uv).splitlines()
    if len(replay) != len(nv):
        raise ValueError("incomplete trim replay")
    replay_bits = Counter()
    replay_hash = sha256()
    bits = Counter()
    errors = Counter()
    worst = {}
    peak = {}
    hashes = [sha256(), sha256()]

    def record(name, number, discrepancy, tolerance):
        if not math.isfinite(discrepancy):
            raise ValueError('nonfinite comparison')
        if discrepancy > peak.get(name, -1.):
            worst[name] = number
            peak[name] = discrepancy
        if discrepancy > tolerance:
            errors[name] += 1

    for i, (shape, cpp, original) in enumerate(zip(fixtures, local, nv, strict=True)):
        kind, x, y, z, w, h, _ = shape
        area = math.pi*w*w if kind else w*h
        center = (x, y, z) if kind else (x+w/2, y+h/2, z)
        a = tuple(map(float, cpp.split()[2:6]))
        b = tuple(map(float, original.split()))
        raw = tuple(map(float, replay[i].split()))
        replay_hash.update(struct.pack('<4d', *raw))
        if struct.pack('<4d', *raw) != struct.pack('<4d', *b):
            replay_bits[['box', 'cylinder', 'frustum'][kind]] += 1
        record('replay_area_relative', i, abs(raw[0]-b[0])/area, 1.e-8)
        record('replay_center', i, math.dist(raw[1:], b[1:]), 1.e-7)
        if struct.pack('<4d', *a) != struct.pack('<4d', *b):
            bits[['box', 'cylinder', 'frustum'][kind]] += 1
        record('area_relative', i, abs(a[0]-b[0])/area, 1.e-8)
        record('center', i, math.dist(a[1:], b[1:]), 1.e-7)
        for j, (name, value) in enumerate((('native', a), ('smlib', b))):
            record(name+'_area_relative', i, abs(value[0]-area)/area, 1.e-8)
            record(name+'_center', i, math.dist(value[1:], center), 1.e-7)
            hashes[j].update(struct.pack('<4d', *value))
    report = dict(reference='NVIDIA USD BRep 3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5',
                  seed=args.seed, count=args.count, replay_differences=replay_bits, bit_differences=bits, outside=errors,
                  maximum=peak, worst=worst, sha256=dict(input=sha256(source.encode()).hexdigest(),
                  uv=sha256(uv.encode()).hexdigest(), replay=replay_hash.hexdigest(),
                  native=hashes[0].hexdigest(), smlib=hashes[1].hexdigest()))
    args.output.write_text(json.dumps(report, indent=2)+'\n')
    print(args.count, bits, replay_bits, errors, peak)
    return bool(errors or bits or replay_bits)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('local', 'nv', 'output'):
        parser.add_argument(name, type=Path)
    parser.add_argument('--seed', type=int, default=34447)
    parser.add_argument('--count', type=int, default=4096)
    raise SystemExit(compare(parser.parse_args()))
