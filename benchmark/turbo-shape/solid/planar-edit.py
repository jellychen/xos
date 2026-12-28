"""Compare retained planar supports and directed sheet trims against the fixed SMLib build."""

import argparse
from collections import Counter, defaultdict
import hashlib
import json
import math
from pathlib import Path
import random
import statistics
import struct
import subprocess

from sewing import number


OPS = ('planar', 'one_hole', 'all_holes', 'outer', 'offset')


def cases():
    """Cycle through twelve axis and inclination choices with exact and fractional coordinates."""
    rng = random.Random(3167521)
    for i in range(768):
        if i % 24 < 12:
            placement = [rng.randint(-100, 100) / 4 for _ in range(3)]
            dimensions = [rng.randint(32, 256) / 4 for _ in range(2)]
            distance = rng.randrange(-200, 201) / 8
        else:
            placement = [rng.uniform(-100., 100.) for _ in range(3)]
            dimensions = [rng.uniform(8., 64.) for _ in range(2)]
            distance = rng.uniform(-25., 25.)
        axis = i % 12
        width, height = dimensions

        def place(x, y):
            p = placement.copy()
            p[axis % 3] += x * width
            p[(axis + 1) % 3] += (1. if axis % 6 < 3 else -1.) * y * height
            if axis >= 6:
                p[(axis + 2) % 3] += x * width * .375
            return p

        # Round input coordinates once before either implementation sees them.
        uv = [(.25, .375), (0., 0.), (1., 0.), (1., .75), (.75, .75), (.75, 1.), (0., 1.),
              (.125, .25), (.125, .5), (.375, .5), (.375, .25),
              (.625, .25), (.625, .5), (.875, .5), (.875, .25)]
        fields = [distance] + [v for xy in uv for v in place(*xy)]
        bits = struct.unpack('>46Q', struct.pack('>46d', *fields))
        for index, op in enumerate(OPS):
            yield op, (index, axis, *bits)


def decode(line):
    """Keep the support poles in order and every trim corner in binary64."""
    values = iter(map(int, line.split()))
    if not next(values):
        if next(values, None) is not None:
            raise ValueError('unexpected rejected result')
        return None

    def point():
        return tuple(next(values) for _ in range(3))

    net = tuple(point() for _ in range(4))
    rings = tuple(tuple(point() for _ in range(next(values))) for _ in range(next(values)))
    if next(values, None) is not None or not rings or any(len(r) < 3 for r in rings):
        raise ValueError('malformed result')
    return net, rings


def gap(p, q):
    return math.dist(tuple(map(number, p)), tuple(map(number, q)))


def match(a, b):
    """Only cyclic shifts are legal. A reversed ring remains a discrepancy."""
    candidates = []
    for ring in a:
        others = []
        for slot, loop in enumerate(b):
            if len(ring) != len(loop):
                continue
            for i in range(len(loop)):
                permuted = loop[i:] + loop[:i]
                error = max(gap(p, q) for p, q in zip(ring, permuted, strict=True))
                others.append((error, ring != permuted, slot))
        if not others:
            return None
        candidates.append(min(others))
    if len(a) != len(b) or len(set(c[2] for c in candidates)) != len(b):
        return None
    return max(c[0] for c in candidates), not any(c[1] for c in candidates)


def run(binary, raw):
    lines = subprocess.check_output([binary], input=raw, timeout=300).splitlines()
    rows = [line.rsplit(b' ', 1) for line in lines]
    return [x for x, _ in rows], [int(t) for _, t in rows]


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('native', type=Path)
    parser.add_argument('reference', type=Path)
    parser.add_argument('output', type=Path)
    parser.add_argument('--other-native', type=Path)
    parser.add_argument('--timing', type=Path)
    args = parser.parse_args()
    rows = list(cases())
    raw = ''.join(' '.join(map(str, row)) + '\n' for _, row in rows).encode()
    a, ta = run(args.native, raw)
    b, tb = run(args.reference, raw)
    if args.other_native and a != run(args.other_native, raw)[0]:
        raise ValueError('native thread configurations disagree')
    groups = defaultdict(Counter)
    timings = defaultdict(list)
    peaks = defaultdict(lambda: dict(support=0., boundary=0.))
    examples = {}
    for (name, row), left, right, t, u in zip(rows, a, b, ta, tb, strict=True):
        stats = groups[name]
        stats['count'] += 1
        x, y = decode(left), decode(right)
        if x is None or y is None:
            key = 'refused' if x == y else 'different'
        else:
            support = max(gap(p, q) for p, q in zip(x[0], y[0], strict=True))
            stats['exact_support'] += int(x[0] == y[0])
            peaks[name]['support'] = max(peaks[name]['support'], support)
            matched = match(x[1], y[1])
            key = 'different'
            if matched:
                error, exact = matched
                stats['exact_boundary'] += int(exact)
                peaks[name]['boundary'] = max(peaks[name]['boundary'], error)
                if support <= 1.e-9 and error <= 1.e-9:
                    key = 'exact' if exact and x[0] == y[0] else 'within'
                    timings[name].append((t, u))
        stats[key] += 1
        if key == 'different':
            examples.setdefault(name, dict(input=row, native=left.decode(), reference=right.decode()))
    result = dict(count=len(rows), modes=2 if args.other_native else 1, groups=groups,
                  peaks=peaks, examples=examples, input=hashlib.sha256(raw).hexdigest(),
                  native=hashlib.sha256(b'\n'.join(a)).hexdigest(),
                  reference=hashlib.sha256(b'\n'.join(b)).hexdigest())
    args.output.write_text(json.dumps(result, sort_keys=True, indent=2) + '\n')
    if args.timing:
        elapsed = {name: list(map(statistics.median, zip(*v))) for name, v in timings.items()}
        args.timing.write_text(json.dumps(elapsed, indent=2, sort_keys=True) + '\n')
    for k, v in groups.items():
        print(k, dict(v), peaks[k])


if __name__ == '__main__':
    main()
