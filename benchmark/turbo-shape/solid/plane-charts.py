"""Check sketch eligibility against SolidCore and independently replay the NVIDIA midpoint."""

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
import sys

PLANES = runpy.run_path(str(Path(__file__).with_name('smlib-planes.py')))
RECORD = struct.Struct('=10d')
EMPTY = (0.,) * 10


def dot(a, b):
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]


def cross(a, b):
    return tuple(a[i-2] * b[i-1] - a[i-1] * b[i-2] for i in range(3))


def unit(a):
    length = math.sqrt(dot(a, a))
    if length > 1.e-9 and math.isfinite(length):
        return tuple(c / length for c in a)
    return None


def chart(data, jet):
    if not jet[0]:
        return EMPTY
    origin = jet[1:4]
    x, y = unit(jet[4:7]), unit(jet[7:10])
    normal = x and y and unit(cross(x, y))
    if not normal:
        return EMPTY
    _, _, width, height = struct.unpack_from('=IIII', data)
    controls = struct.iter_unpack('=4d', memoryview(data)[-32 * width * height:])
    anchor = None
    size = 0.
    for a, b, c, weight in controls:
        if weight <= 0.:
            return EMPTY
        point = (a / weight, b / weight, c / weight)
        if anchor is None:
            anchor = point
            offset = tuple(origin[i] - point[i] for i in range(3))
            distance = abs(dot(offset, normal))
        delta = tuple(point[i] - anchor[i] for i in range(3))
        size = max(size, math.sqrt(dot(delta, delta)))
        distance = max(distance, abs(dot(delta, normal)))
    if distance > 64. * sys.float_info.epsilon * size:
        return EMPTY
    return (1., *origin, *x, *cross(normal, x))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('native', 'smlib', 'rust', 'output'):
        parser.add_argument(name, type=Path)
    parser.add_argument('--seed', type=int, default=64702)
    parser.add_argument('--count', type=int, default=4096)
    args = parser.parse_args()
    kinds = PLANES['KINDS']
    if args.count < len(kinds):
        parser.error('need all patch families')
    programs = ([args.native, '--chart'], [args.smlib, '--chart'], [args.rust])
    hashes = {k: hashlib.sha256() for k in ('input', 'native', 'composed', 'solidcore')}
    groups = {name: Counter() for name in kinds}
    rng = random.Random(args.seed)
    examples = []
    peak = 0.
    for first in range(0, args.count, 4096):
        names = [kinds[i % len(kinds)] for i in range(first, min(first + 4096, args.count))]
        data = [PLANES['patch'](rng, name) for name in names]
        source = b''.join(data)
        hashes['input'].update(source)
        outputs = []
        for program in programs:
            result = subprocess.run(program, input=source, capture_output=True, timeout=120, check=True)
            if len(result.stdout) != len(data) * RECORD.size:
                raise ValueError((program, result.stderr[-200:]))
            outputs.append(result.stdout)
        native, jets, rust = outputs
        hashes['native'].update(native)
        hashes['solidcore'].update(rust)
        for j, name in enumerate(names):
            offset = j * RECORD.size
            local = RECORD.unpack_from(native, offset)
            upstream = RECORD.unpack_from(rust, offset)
            expected = chart(data[j], RECORD.unpack_from(jets, offset))
            encoded = RECORD.pack(*expected)
            hashes['composed'].update(encoded)
            different = encoded != native[offset:offset + RECORD.size]
            decision = local[0] != upstream[0]
            frame = not decision and local != upstream
            groups[name].update(patches=1, accepted=int(local[0]), composed=int(different),
                                rust_decision=int(decision), rust_frame=int(frame))
            if frame:
                peak = max(peak, max(abs(a - b) for a, b in zip(local, upstream)))
            if (decision or different) and len(examples) < 32:
                examples.append((first + j, name, local, expected, upstream))
    totals = {key: sum(group[key] for group in groups.values()) for key in groups[kinds[0]]}
    report = dict(seed=args.seed, reference=PLANES['REFERENCE'],
                  solidcore='2e34587e1c246dbce92b509ae07a7022344798c8',
                  totals=totals, groups=groups, peak_rust_frame_difference=peak, examples=examples,
                  sha256={name: h.hexdigest() for name, h in hashes.items()})
    args.output.write_text(json.dumps(report, indent=2, allow_nan=False) + '\n')
    print(totals, peak)
    if totals['composed']:
        print(examples[:1])
        raise SystemExit(1)


if __name__ == '__main__':
    main()
