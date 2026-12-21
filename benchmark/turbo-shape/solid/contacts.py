"""Compare sorted material contacts with SolidCore and independent boundary labels."""

import argparse
from collections import Counter
import hashlib
import itertools
import json
import math
from pathlib import Path
import random
import statistics
import struct
import subprocess

from topology import encode


KINDS = ('apart', 'vertex', 'edge', 'shared-edge', 'shared-face', 'reverse', 'interval',
         'signed-point', 'signed-range', 'curve', 'nurbs', 'pole', 'embedded', 'void',
         'wire', 'one-ulp', 'repeated', 'mixed', 'junction', 'empty')


def bits(x):
    return struct.unpack('>Q', struct.pack('>d', x))[0]


def fixture(i, rng):
    kind = KINDS[i % len(KINDS)]
    points, edges, curves, faces = [], [], [], []
    groups = [[] for _ in range(rng.randrange(3, 11) if kind in ('mixed', 'junction') else 2)]
    outside, voids, expected = [], [], {}

    def point(p):
        points.append(p)
        return len(points) - 1

    def segment(a, b, desc):
        e = len(edges)
        edges.append((e, point(a), point(b)))
        curves.append(desc)
        return e

    def face(es, pole=None, wires=()):
        f = len(faces)
        loops = [[(e, rng.randrange(2)) for e in es]]
        if pole is not None:
            loops.append(pole)
        faces.append((f, loops))
        return (0, [(f, rng.randrange(2))], wires)

    def add(a, b, mode):
        # Different pairs occupy separate z levels. Only intentional copies can meet.
        z = len(edges) + len(points) + 1
        x = rng.randint(2, 1000000)
        p, q = (x, 0., z), (x + 1, 0., z)
        r, s = (x, 2., z), (x + 1, 2., z)
        desc = (0., 1., rng.randrange(6), rng.randrange(4))
        e = segment(p, q, desc)
        left = (1, [e])
        right = None
        level = -1
        if mode == 'shared-face':
            left = right = face([e, e])
            level = 2
        elif mode == 'shared-edge':
            left, right = face([e, e]), face([e])
            level = 1
        elif mode == 'pole':
            left, right = face([e], point(r)), (2, point(r))
            level = 0
        elif mode == 'embedded':
            left, right = face([segment(r, s, desc)], wires=[e]), (1, [segment(p, q, desc)])
            level = 1
        elif mode == 'void':
            voids.append(left)
            outside.append(left)
            groups[a].append(left)
            groups[b].append((2, point(s)))
            return
        elif mode == 'wire':
            right = (1, [e])
            level = 1
        elif mode == 'empty':
            outside.append(left)
            return
        else:
            u, v, other = p, q, desc
            level = 0
            if mode == 'apart':
                u, v, level = r, s, -1
            elif mode == 'vertex':
                v = s
            elif mode == 'reverse':
                u, v = q, p
            elif mode == 'signed-point':
                u, v, level = (x, -0., z), (x + 1, -0., z), -1
            elif mode == 'one-ulp':
                u, v, level = (math.nextafter(x, 0.), 0., z), s, -1
            elif mode == 'signed-range':
                other = (-0., *desc[1:])
            elif mode == 'interval':
                other = (0., math.nextafter(1., 2.), *desc[2:])
            elif mode == 'curve':
                other = (0., 1., (desc[2] + 1) % 6, desc[3])
            elif mode == 'nurbs':
                other = (0., 1., desc[2], (desc[3] + 1) % 4)
            else:
                level = 1
            copy = segment(u, v, other)
            left, right = face([e, e]), face([copy])
            if mode == 'repeated':
                groups[a].extend([left, left, (1, [segment(p, q, desc)])])
                groups[b].extend([right, (2, point(p))])
        groups[a].append(left)
        groups[b].append(right)
        if level >= 0:
            expected[a, b] = max(expected.get((a, b), -1), level)

    if kind == 'mixed':
        for _ in range(rng.randrange(5, 24)):
            a, b = sorted(rng.sample(range(len(groups)), 2))
            add(a, b, rng.choice(KINDS[:17]))
    elif kind == 'junction':
        add(0, 1, rng.choice(('shared-face', 'wire')))
        for group in groups[2:]:
            group.extend(groups[0])
        expected = {pair: expected[0, 1] for pair in itertools.combinations(range(len(groups)), 2)}
    else:
        add(0, 1, kind)
    regions = [(False, outside)]
    for group in groups:
        rng.shuffle(group)
        regions.append((False, group))
    regions.insert(rng.randrange(1, len(regions) + 1), (True, voids))
    data = encode(regions, faces, edges).rstrip()
    words = [len(points), *(bits(x) for p in points for x in p)]
    for lo, hi, curve, nurbs in curves:
        words.extend((bits(lo), bits(hi), curve, nurbs))
    source = data + b' ' + ' '.join(map(str, words)).encode() + b'\n'
    result = [len(expected)]
    for pair, level in sorted(expected.items()):
        result.extend((*pair, level))
    return source, ' '.join(map(str, result)).encode(), list(expected.values())


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ('native', 'reference', 'report'):
        parser.add_argument(key, type=Path)
    parser.add_argument('--count', type=int, default=2000)
    parser.add_argument('--seed', type=int, default=49811)
    parser.add_argument('--timing', type=Path)
    args = parser.parse_args()
    if args.count < len(KINDS):
        parser.error('need every family')
    commands = {'native': [args.native, '--contacts'], 'reference': [args.reference]}
    rng = random.Random(args.seed)
    hashes = {name: hashlib.sha256() for name in ('input', 'expected', *commands)}
    counts, pairs = Counter(), Counter()

    def replay(key, source, expected):
        run = subprocess.run(commands[key], input=source, check=True, capture_output=True, timeout=90)
        if run.stdout != expected:
            for j, (actual, target) in enumerate(itertools.zip_longest(
                    run.stdout.splitlines(), expected.splitlines())):
                if actual != target:
                    raise ValueError((key, first + j, actual, target, source.splitlines()[j]))
            raise ValueError('output framing')
        return run.stdout, int(run.stderr.strip())

    for first in range(0, args.count, 1000):
        inputs, outputs = [], []
        for i in range(first, min(args.count, first + 1000)):
            data, result, levels = fixture(i, rng)
            inputs.append(data)
            outputs.append(result)
            counts[KINDS[i % len(KINDS)]] += 1
            pairs.update(('vertex', 'edge', 'face')[level] for level in levels)
        source, expected = b''.join(inputs), b'\n'.join(outputs) + b'\n'
        hashes['input'].update(source)
        hashes['expected'].update(expected)
        for key in commands:
            output, _ = replay(key, source, expected)
            hashes[key].update(output)
        if first == 0 and args.timing:
            times = {key: [] for key in commands}
            for r in range(10):
                for key in list(commands)[::1 if r % 2 == 0 else -1]:
                    times[key].append(replay(key, source, expected)[1])
            medians = {k: statistics.median(v) for k, v in times.items()}
            timing = dict(batch=len(inputs), rounds_ns=times, median_ns=medians,
                          speedup=medians['reference'] / medians['native'])
            args.timing.write_text(json.dumps(timing, indent=2) + '\n')
    report = dict(reference='SolidCraft 2e34587e cad-values Brep::region_contacts',
                  seed=args.seed, records=args.count, families=counts, pairs=pairs,
                  sha256={k: v.hexdigest() for k, v in hashes.items()}, mismatches=0)
    args.report.write_text(json.dumps(report, indent=2) + '\n')
    print(args.count, pairs)


if __name__ == '__main__':
    main()
