"""Compare integrated properties on all six oriented faces of independently built boxes."""

import argparse
from collections import Counter
from hashlib import sha256
import json
import math
from pathlib import Path
import random
import struct
import subprocess


def generate(seed, count):
    rng = random.Random(seed)
    for i in range(count):
        offset = (0., 1.e2, 1.e4, 1.e5)[i % 4]
        size = [2 ** rng.uniform(-3., 8.) for _ in range(3)]
        origin = [rng.uniform(-offset, offset) for _ in range(3)]
        if i % 7 == 0:
            size = [size[0]] * 3
        if i % 11 == 0:
            origin[i % 3] = -size[i % 3]
        yield origin, size


def planes(app, data, count):
    lines = subprocess.check_output([app, '--planes'], input=data, text=True).splitlines()
    if len(lines) != count * 6:
        raise ValueError('missing or extra planes')
    for i in range(count):
        faces = {}
        for row in lines[6*i:6*i+6]:
            x, y, z, area, *center = map(float, row.split())
            if len(center) != 3 or not all(map(math.isfinite, (x, y, z, area, *center))):
                raise ValueError('invalid face measurement')
            normal = (x, y, z)
            axis = max(range(3), key=lambda a: abs(normal[a]))
            if abs(abs(normal[axis])-1.) > 1.e-12 or any(normal[j] for j in range(3) if j != axis):
                raise ValueError('invalid box normal')
            faces[axis, normal[axis] > 0] = (area, *center)
        if len(faces) != 6:
            raise ValueError('duplicate box direction')
        yield faces


def charts(app, data, count):
    """Sort both sets by oriented UV basis without assuming primitive face numbers."""
    rows = subprocess.check_output([app, '--box-uv'], input=data, text=True).splitlines()
    if len(rows) != count * 6:
        raise ValueError('missing or extra UV chart')
    for i in range(count):
        values = [tuple(map(float, row.split())) for row in rows[6*i:6*i+6]]
        if any(len(v) != 71 or not all(map(math.isfinite, v)) for v in values):
            raise ValueError('invalid UV chart')
        if len({v[3:9] for v in values}) != 6:
            raise ValueError('duplicate plane basis')
        yield sorted(values, key=lambda v: v[3:9])


def check_charts(args, data):
    """Check the complete chart records in bounded batches before integration."""
    lines = data.splitlines(keepends=True)
    hashes = [sha256(), sha256()]
    different = Counter()
    examples = {}
    for start in range(0, len(lines), 256):
        batch = lines[start:start+256]
        text = ''.join(batch)
        local = charts(args.local, text, len(batch))
        nv = charts(args.nv, text, len(batch))
        for i, (aa, bb) in enumerate(zip(local, nv, strict=True), start):
            for j, (a, b) in enumerate(zip(aa, bb, strict=True)):
                raw = [struct.pack('<71d', *v) for v in (a, b)]
                for k in range(2):
                    hashes[k].update(raw[k])
                if raw[0] != raw[1]:
                    for k in range(71):
                        if raw[0][8*k:8*k+8] != raw[1][8*k:8*k+8]:
                            different[k] += 1
                            examples.setdefault(k, [i, j, a[k], b[k]])
    result = dict(reference='NVIDIA USD BRep 3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5',
                  seed=args.seed, boxes=len(lines), faces=len(lines)*6, fields=71,
                  differences=different, examples=examples,
                  sha256=dict(input=sha256(data.encode()).hexdigest(), native=hashes[0].hexdigest(),
                              smlib=hashes[1].hexdigest()))
    args.output.write_text(json.dumps(result, indent=2)+'\n')
    print(result['faces'], different)
    return bool(different)


def compare(args):
    cases = list(generate(args.seed, args.count))
    data = ''.join(' '.join(map(str, (0, *o, *s)))+'\n' for o, s in cases)
    if args.uv:
        return check_charts(args, data)
    hashes = [sha256(), sha256()]
    different = Counter()
    outside = Counter()
    maximum = Counter()
    examples = {}
    local = planes(args.local, data, len(cases))
    nv = planes(args.nv, data, len(cases))
    for i, ((origin, size), a, b) in enumerate(zip(cases, local, nv, strict=True)):
        for axis, positive in sorted(a):
            key = (axis, positive)
            name = ('+' if positive else '-') + 'xyz'[axis]
            center = [x + .5*y for x, y in zip(origin, size)]
            center[axis] = origin[axis] + size[axis] if positive else origin[axis]
            area = size[(axis+1) % 3] * size[(axis+2) % 3]
            raw = [struct.pack('<4d', *values[key]) for values in (a, b)]
            if raw[0] != raw[1]:
                different[name] += 1
                examples.setdefault(name, [i, origin, size, a[key], b[key]])
            for j, label in enumerate(('native', 'smlib')):
                hashes[j].update(raw[j])
                value = (a, b)[j][key]
                da = abs(value[0]-area)/area
                dc = math.dist(value[1:], center)
                maximum[label+'_area_relative'] = max(maximum[label+'_area_relative'], da)
                maximum[label+'_center'] = max(maximum[label+'_center'], dc)
                if da > 1.e-8 or dc > 1.e-7:
                    outside[label] += 1
                    examples.setdefault(label, [i, name, origin, size, value])
    report = dict(reference='NVIDIA USD BRep 3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5',
                  seed=args.seed, boxes=len(cases), faces=len(cases)*6,
                  differences=different, outside=outside, maximum=maximum, examples=examples,
                  sha256=dict(input=sha256(data.encode()).hexdigest(), native=hashes[0].hexdigest(),
                              smlib=hashes[1].hexdigest()))
    args.output.write_text(json.dumps(report, indent=2)+'\n')
    print(report['faces'], different, outside, maximum)
    return bool(different or outside)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('local', 'nv', 'output'):
        parser.add_argument(name, type=Path)
    parser.add_argument('--seed', type=int, default=59443)
    parser.add_argument('--count', type=int, default=20000)
    parser.add_argument('--uv', action='store_true', help='compare all UV control records')
    args = parser.parse_args()
    if args.count <= 0:
        parser.error('count must be positive')
    raise SystemExit(compare(args))
