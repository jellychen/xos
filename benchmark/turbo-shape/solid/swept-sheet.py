"""Replay uncapped linear sweeps against SMLib, including every directed edge and weighted pole."""

import argparse
from collections import Counter, defaultdict
import hashlib
from itertools import islice
import json
import math
from pathlib import Path
import random
import statistics
import struct
import subprocess


def bits(value):
    return struct.unpack('<Q', struct.pack('<d', value))[0]


def value(number):
    return struct.unpack('<d', struct.pack('<Q', number))[0]


def sketches(count):
    """Generate simple contours and chains in six signed coordinate frames."""
    rng = random.Random(447092)
    for i in range(count):
        family = ('open', 'closed', 'oblique', 'conic', 'cubic', 'mixed')[i % 6]
        axis = i // 6 % 6
        fractional = (i // 36) % 2

        def scalar(a, b):
            if fractional:
                return rng.uniform(a, b)
            return rng.randrange(8 * a, 8 * b) / 8

        low = scalar(-12, 12)
        high = low + scalar(1, 32)
        x, y = scalar(-32, 32), scalar(-32, 32)
        start = (x, y, 1.)
        rows = []
        if family == 'closed':
            w, h = scalar(2, 24), scalar(2, 24)
            corners = [(x, y), (x + w, y), (x + w, y + h), (x, y + h)]
            if (i // 72) % 2:
                corners = list(reversed(corners))
            rows = [[(*a, 1.), (*b, 1.)] for a, b in zip(corners, corners[1:] + corners[:1])]
        else:
            for j in range(rng.randrange(1, 7)):
                width, rise = scalar(2, 12), scalar(1, 7) * (-1 if j % 2 else 1)
                kind = ('oblique', 'conic', 'cubic')[j % 3] if family == 'mixed' else family
                if kind == 'open':
                    end = (x + (0 if j % 2 else width), y + (abs(rise) if j % 2 else 0), 1.)
                else:
                    end = (x + width, y + rise, 1.)
                row = [start]
                if kind == 'conic':
                    row.append((x + width * .5, y + .25 * rise, rng.choice([.5, .75, 1.25, 1.5])))
                if kind == 'cubic':
                    row.extend([(x + width * .25, y + .75 * rise, 1.),
                                (x + width * .75, y + .25 * rise, 1.)])
                rows.append([*row, end])
                start = end
                x, y = end[:2]
        record = [len(rows), axis, bits(low), bits(high)]
        for row in rows:
            record.append(len(row))
            record.extend(bits(v) for p in row for v in p)
        yield family, ' '.join(map(str, record)).encode() + b'\n'


def decode(row, with_knots=False):
    """Preserve face order, loop orientation, and the first index of each shared edge."""
    words = iter(map(int, row.split()))
    ok = next(words)
    topology, net, vertices, knots = [ok], [], [], []
    if ok:
        sheet, faces, edges, points = (next(words) for _ in range(4))
        topology.extend([sheet, faces, edges, points])
        for _ in range(faces):
            u, v = next(words), next(words)
            topology.extend([u, v])
            if with_knots:
                for count in (u, v):
                    degree = next(words)
                    if degree < 1 or degree >= count:
                        raise ValueError("invalid wall degree")
                    topology.append(degree)
                    knots.extend(next(words) for _ in range(count+degree+1))
            net.extend(next(words) for _ in range(u * v * 4))
            rings = next(words)
            topology.append(rings)
            for _ in range(rings):
                size = next(words)
                topology.append(size)
                for _ in range(size):
                    topology.append(next(words))
                    vertices.extend(next(words) for _ in range(4))
    if next(words, None) is not None:
        raise ValueError('trailing fields')
    if with_knots:
        return topology, net, vertices, knots
    return topology, net, vertices


def compare(a, b):
    if a == b:
        return 0.
    if len(a) != len(b):
        raise ValueError('inconsistent control or vertex count')
    result = max(abs(value(x) - value(y)) for x, y in zip(a, b, strict=True))
    if not math.isfinite(result):
        raise ValueError('nonfinite output')
    return result


def replay(binary, payload):
    raw = subprocess.check_output([binary], input=payload, timeout=240).splitlines()
    return [(r, int(t)) for r, t in (row.rsplit(b' ', 1) for row in raw)]


def check_contacts(args):
    """Keep the full reference stream where topological sheet status misses geometric contact."""
    fixtures = {
        'crossing': [(0, 0), (4, 0), (3, 2), (1, -2)],
        'foldback': [(0, 0), (4, 0), (1, 0)],
        'endpoint_on_edge': [(0, 0), (4, 0), (3, 2), (2, 0)],
        'interior_crossing': [(0, 0), (4, 0), (3, 2), (1, 2), (1, 3), (3, 1)],
    }
    report = {}
    for name, points in fixtures.items():
        record = [len(points) - 1, 0, bits(0.), bits(1.)]
        for a, b in zip(points, points[1:]):
            record.extend((2, *map(bits, (*a, 1., *b, 1.))))
        raw = (' '.join(map(str, record)) + '\n').encode()
        (native, _), = replay(args.native, raw)
        (reference, _), = replay(args.reference, raw)
        if args.other_native and native != replay(args.other_native, raw)[0][0]:
            raise ValueError(('refusal disagreement', name))
        topology = decode(reference)[0]
        if native != b'0' or topology[:2] != [1, 1]:
            raise ValueError(('review geometric contact', name, native, topology))
        report[name] = dict(profile=points, source=raw.decode().strip(),
                            native=native.decode(), reference=reference.decode(),
                            incidence=topology[:5])
    # A complete circle repeats a seam edge in the reference and has two walls locally.
    record = [1, 0, bits(0.), bits(4.), 1, *map(bits, (1., 2., 3.))]
    raw = (' '.join(map(str, record)) + '\n').encode()
    (native, _), = replay(args.native, raw)
    (reference, _), = replay(args.reference, raw)
    if args.other_native and native != replay(args.other_native, raw)[0][0]:
        raise ValueError('periodic sheet disagreement')
    tx, px, _ = decode(native)
    ty, py, _ = decode(reference)
    if (tx != [1, 1, 2, 6, 4, 5, 2, 1, 4, 0, 1, 2, 3, 5, 2, 1, 4, 2, 4, 0, 5] or
            ty != [1, 1, 1, 3, 2, 9, 2, 1, 4, 0, 1, 0, 2]):
        raise ValueError('unexpected periodic seam')
    # Each half must match all five columns of the original cylinder on both rows.
    error = max(compare(px[40 * h + 20 * side:40 * h + 20 * side + 20],
                        py[16 * h + 36 * side:16 * h + 36 * side + 20])
                for h in (0, 1) for side in (0, 1))
    if error > 1.e-12:
        raise ValueError('changed periodic geometry')
    report['circle'] = dict(source=raw.decode().strip(), native=native.decode(),
                            reference=reference.decode(), pole_error=error)
    args.contacts.write_text(json.dumps(report, sort_keys=True, indent=2) + '\n')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('native', 'reference', 'output'):
        parser.add_argument(name, type=Path)
    parser.add_argument('--other-native', type=Path)
    parser.add_argument('--count', type=int, default=4608)
    parser.add_argument('--timing', type=Path)
    parser.add_argument('--contacts', type=Path)
    args = parser.parse_args()
    if args.count < 72:
        parser.error('need both coordinate distributions in all frames')
    if args.contacts:
        check_contacts(args)
    cases = sketches(args.count)
    hashes = {k: hashlib.sha256() for k in ('input', 'native', 'reference')}
    stats = defaultdict(Counter)
    peaks = dict(poles=0., vertices=0.)
    timing = defaultdict(list)
    examples = {}
    for first in range(0, args.count, 1024):
        batch = list(islice(cases, 1024))
        if len(batch) != min(1024, args.count - first):
            raise ValueError('incomplete input batch')
        raw = b''.join(row for _, row in batch)
        hashes['input'].update(raw)
        a = replay(args.native, raw)
        b = replay(args.reference, raw)
        if args.other_native:
            other = replay(args.other_native, raw)
            if any(x != y for (x, _), (y, _) in zip(a, other, strict=True)):
                raise ValueError('thread configurations disagree')
        for key, records in (('native', a), ('reference', b)):
            if first:
                hashes[key].update(b'\n')
            hashes[key].update(b'\n'.join(row for row, _ in records))
        for (name, source), (x, t), (y, u) in zip(batch, a, b, strict=True):
            group = stats[name]
            group['count'] += 1
            tx, px, vx = decode(x)
            ty, py, vy = decode(y)
            key = 'different'
            if tx == ty and tx[0] and tx[1]:
                group['topology'] += 1
                group['faces'] += tx[2]
                group['exact_poles'] += int(px == py)
                group['exact_vertices'] += int(vx == vy)
                net, vertices = compare(px, py), compare(vx, vy)
                peaks['poles'] = max(peaks['poles'], net)
                peaks['vertices'] = max(peaks['vertices'], vertices)
                if x == y:
                    key = 'exact'
                    if args.timing:
                        timing[name].append((t, u))
                elif max(net, vertices) <= 1.e-9:
                    key = 'within'
            group[key] += 1
            if key != 'exact':
                examples.setdefault(name, dict(input=source.decode().strip(),
                                              local=x.decode(), reference=y.decode()))

    report = dict(count=args.count, modes=2 if args.other_native else 1, groups=stats,
                  peaks=peaks, examples=examples,
                  **{k: digest.hexdigest() for k, digest in hashes.items()})
    args.output.write_text(json.dumps(report, indent=2, sort_keys=True) + '\n')
    if args.timing:
        elapsed = {k: list(map(statistics.median, zip(*v))) for k, v in timing.items()}
        args.timing.write_text(json.dumps(elapsed, indent=2, sort_keys=True) + '\n')
    print(sum(stats.values(), Counter()), peaks)
    if any(group['different'] for group in stats.values()):
        raise ValueError('mismatched input or geometry')


if __name__ == '__main__':
    main()
