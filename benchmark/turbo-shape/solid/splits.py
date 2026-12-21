"""Cross-check plane partitions and imprints against signed simplex integrals and SolidCore."""

import argparse
import itertools
import json
import math
from pathlib import Path
import random
import statistics
import subprocess


def cross(a, b):
    return tuple(a[i-2]*b[i-1] - a[i-1]*b[i-2] for i in range(3))


def unit(a):
    length = math.hypot(*a)
    return tuple(x / length for x in a)


def fixtures(count):
    """Alternate axis cuts, oblique cuts, imprints and complete cylinders."""
    rng = random.Random(910388)
    for i in range(count):
        size = tuple(rng.uniform(2, 10) for _ in range(3))
        kind = (0, 1, 0, 1, 0, 1, 3, 2)[i % 8]
        ratio = rng.uniform(.24, .76)
        if kind == 2:
            yield kind, size, (0, 0, ratio * size[2]), (1, 0, 0), (0, rng.choice([-1, 1]), 0)
            continue
        active = (1, 1, 2, 2, 3, 3, 3)[i % 8]
        while True:
            axes = rng.sample(range(3), active)
            n = unit([rng.choice([-1, 1])*rng.uniform(.5, 1.5) if j in axes else 0
                      for j in range(3)])
            origin = tuple((ratio if n[j] > 0 else 1-ratio) * size[j] for j in range(3))
            distances = [sum((p-o)*x for p, o, x in zip(vertex, origin, n))
                         for vertex in itertools.product(*[(0, d) for d in size])]
            if min(map(abs, distances)) > .005:
                break
        axis = min(range(3), key=lambda j: abs(n[j]))
        u = unit(cross(n, [int(j == axis) for j in range(3)]))
        yield kind, size, origin, u, cross(n, u)


def encode(rows):
    return ''.join(' '.join(map(str, (i, kind, *size, *origin, *u, *v))) + '\n'
                   for i, (kind, size, origin, u, v) in enumerate([rows[0], *rows]))


def execute(binary, stream):
    result = subprocess.run([binary, '--split-trial'], input=stream, capture_output=True,
                            text=True, check=True, timeout=120)
    lines = result.stdout.splitlines()
    assert len(lines) == stream.count('\n')
    assert lines[0].split()[1:] == lines[1].split()[1:]
    elapsed = int(next(line.split()[1] for line in result.stderr.splitlines()
                       if line.startswith('split_ns ')))
    return lines[1:], elapsed / 1e6


def integral(width, h):
    """Signed simplex sum for a clipped unit box and derivative in plane distance."""
    active = [i for i, w in enumerate(width) if w]
    degree = len(active)
    scale = math.factorial(degree) * math.prod(width[j] for j in active)
    volume = area = 0.
    moment = [0.] * len(width)
    for mask in range(1 << degree):
        shift = [active[j] for j in range(degree) if mask >> j & 1]
        t = h - sum(width[j] for j in shift)
        if t <= 0:
            continue
        term = (-1)**len(shift) * t**degree / scale
        volume += term
        area += degree * term / t
        for i, w in enumerate(width):
            moment[i] += term * ((i in shift) + t / (w*(degree+1)) if w else .5)
    return volume, area, moment


def exact(row):
    """Compute mass, first moments, surface area and number of split faces independently."""
    kind, size, origin, u, v = row
    n = unit(cross(u, v))
    if kind == 2:
        radius, _, height = size
        z = origin[2]
        values = [(2*math.pi*radius*(radius+d), math.pi*radius**2*d, 0., 0., center)
                  for d, center in ((z, z/2), (height-z, (height+z)/2))]
        return 0, values if n[2] > 0 else values[::-1]
    width = [abs(x)*d for x, d in zip(n, size)]
    level = sum(x*(p if x > 0 else p-d) for x, p, d in zip(n, origin, size))
    total = math.prod(size)
    surface = sum(2*total/d for d in size)
    fraction, density, moment = integral(width, level)
    area = 0.
    splits = 0
    for i, w in enumerate(width):
        remaining = width[:i] + width[i+1:]
        for offset in (0., w):
            t = level-offset
            if t >= sum(remaining):
                area += total/size[i]
            elif t > 0:
                area += total/size[i]*integral(remaining, t)[0]
                splits += 1
    if kind == 1:
        return splits, [(surface, total, *(d/2 for d in size))]
    center = [d*(m if x >= 0 else fraction-m)/fraction
              for d, m, x in zip(size, moment, n)]
    other = [(d*.5-fraction*c)/(1-fraction) for d, c in zip(size, center)]
    return 0, [(area+density*total, total*fraction, *center),
               (surface-area+density*total, total*(1-fraction), *other)]


def errors(actual, expected):
    return [abs(actual[0]/expected[0]-1), abs(actual[1]/expected[1]-1),
            max(abs(x-y) for x, y in zip(actual[2:], expected[2:]))]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('reference', help='Rust executable or - for analytic stress')
    parser.add_argument('local')
    parser.add_argument('output', type=Path)
    parser.add_argument('--count', type=int, default=1024)
    parser.add_argument('--runs', type=int, default=1)
    parser.add_argument('--kind', choices=('box', 'imprint', 'cylinder', 'sheet'))
    args = parser.parse_args()
    assert args.count > 0 and args.runs > 0
    binaries = {'cpp': args.local}
    if args.reference != '-':
        binaries['rust'] = args.reference
    peak = {key: [0., 0., 0.] for key in binaries}
    if 'rust' in peak:
        peak['pair'] = [0., 0., 0.]
    times = {key: [0.]*args.runs for key in binaries}
    counts = [0, 0, 0, 0]
    differences = [0, 0, 0, 0]
    source = fixtures(args.count)
    if args.kind:
        selected = ('box', 'imprint', 'cylinder', 'sheet').index(args.kind)
        source = (row for row in fixtures(8*args.count) if row[0] == selected)
    for begin in range(0, args.count, 256):
        rows = list(itertools.islice(source, 256))
        stream = encode(rows)
        outputs = {}
        for iteration in range(args.runs):
            for key in list(binaries)[::(-1)**iteration]:
                lines, elapsed = execute(binaries[key], stream)
                assert lines == outputs.setdefault(key, lines)
                times[key][iteration] += elapsed
        for i, row in enumerate(rows):
            added, expected = exact(row)
            kind = row[0]
            counts[kind] += 1
            observed = {}
            topology = {}
            for key, lines in outputs.items():
                fields = lines[i].split()
                assert len(fields) == 2+8*len(expected), (key, begin+i, fields, row)
                assert int(fields[0]) == i+1 and int(fields[1]) == added, (key, begin+i, fields, added)
                topology[key] = [fields[j:j+3] for j in range(2, len(fields), 8)]
                observed[key] = [list(map(float, fields[j:j+5])) for j in range(5, len(fields), 8)]
                for actual, target in zip(observed[key], expected):
                    error = errors(actual, target)
                    assert all(e < 1e-8 for e in error), (key, begin+i, error, row, actual, target)
                    peak[key] = list(map(max, peak[key], error))
            if 'rust' in outputs:
                differences[kind] += topology['cpp'] != topology['rust']
                for a, b in zip(observed['cpp'], observed['rust']):
                    error = errors(a, b)
                    assert all(e < 1e-8 for e in error), (begin+i, error)
                    peak['pair'] = list(map(max, peak['pair'], error))
    report = {'seed': 910388, 'passed': args.count,
              'kinds': ['box_split', 'box_imprint', 'cylinder_split', 'sheet_split'], 'counts': counts,
              'metrics': ['relative_area', 'relative_volume', 'absolute_centroid'],
              'maximum_error': peak}
    if args.kind:
        report['kind'] = args.kind
    if 'rust' in outputs:
        report['topology_count_differences'] = differences
    if args.runs > 1:
        report['split_ms'] = times
        if 'rust' in times:
            report['ratio'] = statistics.median(times['rust'])/statistics.median(times['cpp'])
    payload = json.dumps(report, indent=2, allow_nan=False)
    print(payload)
    args.output.write_text(payload+'\n')


if __name__ == '__main__':
    main()
