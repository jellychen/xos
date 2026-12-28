"""Cross-check retained records and measure exchange separately from construction."""

import argparse
from collections import Counter
from hashlib import sha256
import json
import math
from pathlib import Path
import random
import statistics
import struct
import subprocess

NAMES = ['box', 'cylinder', 'frustum', 'sphere', 'extrusion', 'duct']


def cases(rounds):
    rng = random.Random(672875)
    for _ in range(rounds):
        x, y, z = (rng.randint(-128, 128)/8 for _ in range(3))
        a = rng.randint(16, 128)/8
        b = rng.randint(4, int(8*a)-1)/8
        h = rng.randint(8, 160)/8
        for mode in range(len(NAMES)):
            yield mode, x, y, z, a, b, h


def exact(case):
    mode, x, y, z, a, b, h = case
    if mode in (0, 4, 5):
        material = a*b*(.75 if mode == 5 else 1.)
        area = 2*material+(3 if mode == 5 else 2)*(a+b)*h
        return material*h, area, x+a/2, y+b/2, z+h/2
    if mode == 3:
        return 4*math.pi*a**3/3, 4*math.pi*a*a, x, y, z
    if mode == 1:
        b = a
    d = a*a+a*b+b*b
    area = math.pi*(a*a+b*b+(a+b)*math.hypot(h, a-b))
    return math.pi*h*d/3, area, x, y, z+h*(a*a+2*a*b+3*b*b)/(4*d)


def data_for(batch):
    return ''.join(' '.join(map(str, values))+'\n' for values in batch).encode()


def run(program, data, timing=False):
    args = [program, '--timing'] if timing else [program]
    p = subprocess.run(args, input=data, capture_output=True)
    if p.returncode:
        raise RuntimeError((program, p.returncode, len(p.stdout.splitlines()),
                            p.stderr.decode()[-3500:]))
    return p.stdout, int(p.stderr) if timing else 0


def decode(row):
    v = list(map(float, row.split()))
    if not all(map(math.isfinite, v)) or len(v) != 8+4*v[2]:
        raise ValueError('malformed record')
    return tuple(map(int, v[:3])), v[3:8], [v[j:j+4] for j in range(8, len(v), 4)]


def compare(case, row, ref, result):
    mode = case[0]
    shape, mass, vertices = decode(row)
    other, reference, points = decode(ref)
    result['cases'] += 1
    if shape != other:
        result['different_counts'] += 1
        if mode not in (1, 2) or shape != (4, 6, 4) or other != (3, 3, 2):
            raise ValueError(('incidence', case, shape, other))
    for key, values in (('native', mass), ('reference', reference)):
        for j, (a, b) in enumerate(zip(values, exact(case))):
            err = abs(a-b)/(1+abs(b)) if j < 2 else abs(a-b)
            field = key+('_mass_scaled' if j < 2 else '_center_absolute')
            result[field] = max(result[field], err)
            if err > 1e-8:
                raise ValueError((field, case, a, b))
    if struct.pack('5d', *mass) != struct.pack('5d', *reference):
        result['different_mass_bits'] += 1
    if any(v[3] != 2e-5 for v in vertices):
        raise ValueError(('native default tolerance', case))
    for p in points:
        closest = min(range(len(vertices)), key=lambda i: math.dist(vertices[i][:3], p[:3]))
        actual = vertices.pop(closest)
        gap = abs(actual[3]-p[3])
        result['tolerance_absolute'] = max(result['tolerance_absolute'], gap)
        result['different_vertex_tolerances'] += int(gap != 0.)
        if gap and (mode != 2 or gap > 1e-12):
            raise ValueError(('vertex tolerance mismatch', case, actual, p))
        distance = math.dist(actual[:3], p[:3])
        result['vertex_absolute'] = max(result['vertex_absolute'], distance)
        if distance > 1e-8:
            raise ValueError(('vertex position', case, distance))
    if vertices:
        result['extra_seam_vertices'] += len(vertices)
        _, x, y, z, a, b, h = case
        for u, v, w, _ in vertices:
            radius = a if mode == 1 or abs(w-z)<1e-8 else b
            if min(abs(w-z),abs(w-z-h))>1e-8 or abs(math.hypot(u-x, v-y)-radius) > 1e-8:
                raise ValueError(('seam', case, u, v, w))


def times(args, batch):
    data = data_for(batch)
    programs = [args.native, args.rust]
    expected = [run(exe, data)[0] for exe in programs]
    samples = [[], []]
    for k in range(5):
        for i in [k % 2, 1-k % 2]:
            out, dt = run(programs[i], data, True)
            if out != expected[i]:
                raise ValueError(('unstable', programs[i]))
            samples[i].append(dt)
    return dict(queries=len(batch), native_ns=samples[0], reference_ns=samples[1],
                rust_over_native=statistics.median(samples[1])/statistics.median(samples[0]))


def save(path, payload):
    path.write_text(json.dumps(payload, indent=2, sort_keys=True)+'\n')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ['native', 'rust', 'out']:
        parser.add_argument('--'+key, required=True, type=Path)
    parser.add_argument('--replay', action='append', default=[], type=Path)
    parser.add_argument('--timings', type=Path)
    parser.add_argument('--rounds', type=int, default=2048)
    args = parser.parse_args()
    if args.rounds < 1:
        parser.error('positive round count required')
    results = {name: Counter() for name in NAMES}
    batch = list(cases(args.rounds))
    data = data_for(batch)
    original = run(args.rust, data)[0]
    native = run(args.native, data)[0]
    for exe in args.replay:
        if native != run(exe, data)[0]:
            raise ValueError(('replay differs', exe))
    left, right = native.splitlines(), original.splitlines()
    if len(left) != len(batch) or len(right) != len(batch):
        raise ValueError('record counts')
    for case, row, ref in zip(batch, left, right):
        compare(case, row, ref, results[NAMES[case[0]]])
    save(args.out, dict(queries=len(batch), families=results, replays=[p.name for p in args.replay],
                        inputs=sha256(data).hexdigest(), reference=sha256(original).hexdigest(),
                        native=sha256(native).hexdigest()))
    print(len(batch), sum(row['different_counts'] for row in results.values()))
    if args.timings:
        same = [r for r in batch if r[0] not in (1, 2)][:1024]
        timing = times(args, same)
        save(args.timings, timing)
        print(timing)


if __name__ == '__main__':
    main()
