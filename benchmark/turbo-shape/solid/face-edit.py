"""Check oriented trims and raw coordinates for identical held face edits against SMLib."""

import argparse
from collections import Counter, defaultdict
import hashlib
import json
import math
from pathlib import Path
import random
import statistics
import subprocess

from sewing import number, volume


def cases():
    """Alternate exactly representable and fractional boxes with both offset signs."""
    rng = random.Random(0x5E117)
    for i in range(256):
        x, y, z = [rng.randrange(32, 513) / 8 if i % 2 == 0 else rng.uniform(4., 64.)
                   for _ in range(3)]
        d = (1. if i % 4 < 2 else -1.) * (rng.randrange(2, 25) / 32 if i % 2 == 0 else rng.uniform(.05, .75))
        for op in ('face', 'pair', 'move', 'turn', 'flip', 'draft', 'tool',
                   'shell', 'corner', 'thicken', 'fold'):
            value = abs(d) if op in ('shell', 'corner') else d
            if op == 'draft':
                value = math.copysign(min(.15, .4 * x / z), d)
            if op == 'turn' and x + d <= z * math.tan(.125) + .1:
                continue
            yield op, (op, x, y, z, value)
    for op in ('shell', 'thicken'):
        for d in (.00001, .000019, .00002, .000021, .00003, .00004, .00005, .0001, .0005):
            yield op + '_limit', (op, 4, 3, 2, d)
    yield 'shell_limit', ('shell', 4, 3, 2, 1.2)
    for op in ('shell', 'corner'):
        for x in (1, 2, 10, 13.2, 125):
            for d in (.00001999, .00002, .0000201, .000025, .0000299, .00003, .00003001, .000031):
                yield 'shell_limit', (op, x, 7, 5, d)


def decode(raw):
    """Keep all the original bit patterns, even if the reference result is an open shell."""
    stream = iter(map(int, raw.split()))
    header = tuple(next(stream) for _ in range(5))
    inward = next(stream)
    faces = tuple(tuple(tuple(tuple(next(stream) for _ in range(3)) for _ in range(next(stream)))
                        for _ in range(next(stream))) for _ in range(header[-1]))
    if next(stream, None) is not None:
        raise ValueError('unexpected data after last loop')
    return header, faces, inward


def ordered(faces, ids, opposite=False):
    """Allow different start corners, loops and faces, preserving face membership and winding."""
    result = []
    for face in faces:
        loops = []
        for ring in face:
            indices = tuple(ids[p] for p in ring)
            if opposite:
                indices = indices[::-1]
            loops.append(min(indices[i:] + indices[:i] for i in range(len(indices))))
        result.append(sorted(loops))
    return sorted(result)


def compare(a, b, group, peak):
    """Match unique vertices geometrically, then compare directed incidence without rounding."""
    (ha, fa, ma), (hb, fb, mb) = decode(a), decode(b)
    if ha[:2] == (1, 0):
        raise ValueError('published non-manifold body')
    if ha != hb:
        group['different'] += 1
        group['reference_open'] += int(hb[:2] == (1, 0))
        return False
    if not ha[0]:
        group['refused'] += 1
        return True
    left, right = [{p: tuple(map(number, p)) for face in faces for ring in face for p in ring}
                   for faces in (fa, fb)]
    if any(len(side) != ha[2] for side in (left, right)):
        raise ValueError('vertex count disagrees with trims')
    ids = {p: i for i, p in enumerate(left)}
    matches = {}
    error = 0.
    for p, v in left.items():
        distance, q = min((math.dist(v, w), q) for q, w in right.items())
        if q in matches or not math.isfinite(distance):
            raise ValueError('non-bijective vertex match')
        matches[q] = ids[p]
        error = max(error, distance)
    peak['position'] = max(peak['position'], error)
    native = ordered(fa, ids)
    direct = native == ordered(fb, matches)
    group['upward_differs'] += int(ma != mb)
    group['inward_reference_faces'] += mb.bit_count()
    va, vb = (volume([r for f in faces for r in f]) for faces in (fa, fb))
    if not (va > 0. and math.isfinite(va) and math.isfinite(vb)):
        raise ValueError('invalid oriented volume')
    peak['volume'] = max(peak['volume'], abs(va - vb))
    group['same_counts'] += 1
    group['directed'] += int(direct)
    group['opposite'] += int(not direct and native == ordered(fb, matches, True))
    group['exact_positions'] += int(left.keys() == right.keys())
    if direct and error <= 1.e-9 and abs(va - vb) <= 1.e-9 * max(1., va):
        group['bit_equal' if left.keys() == right.keys() else 'within'] += 1
        return True
    group['different'] += 1
    return False


def run(binary, batch):
    """Split the elapsed field from the exact reproducible body output."""
    rows = subprocess.check_output([binary], input=batch).splitlines()
    samples = [row.rsplit(b' ', 1) for row in rows]
    return [s for s, _ in samples], [int(t) for _, t in samples]


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('native', type=Path)
    parser.add_argument('reference', type=Path)
    parser.add_argument('output', type=Path)
    parser.add_argument('--timings', type=Path)
    parser.add_argument('--other-native', type=Path,
                        help='Require an identical native replay with a second threading mode')
    args = parser.parse_args()
    fixtures = list(cases())
    batch = ''.join(' '.join(map(str, row)) + '\n' for _, row in fixtures).encode()
    native, nt = run(args.native, batch)
    reference, rt = run(args.reference, batch)
    groups, peaks = defaultdict(Counter), defaultdict(lambda: dict(position=0., volume=0.))
    times = defaultdict(list)
    differences = {}
    for ((name, row), a, b, n, r) in zip(fixtures, native, reference, nt, rt, strict=True):
        group = groups[name]
        group['count'] += 1
        if compare(a, b, group, peaks[name]):
            if a.startswith(b'1 1 '):
                times[name].append((n, r))
        else:
            key = str(row) if name.endswith('_limit') else name
            differences.setdefault(key, dict(input=row, native=a.decode(), reference=b.decode()))
    results = dict(rows=len(fixtures), inputs=hashlib.sha256(batch).hexdigest(),
                   native=hashlib.sha256(b'\n'.join(native)).hexdigest(),
                   reference=hashlib.sha256(b'\n'.join(reference)).hexdigest(),
                   groups=groups, peaks=peaks, examples=differences)
    closed = [b for b in reference if b.startswith(b'1 1 ')]
    results['reference_closed'] = hashlib.sha256(b'\n'.join(closed)).hexdigest()
    if args.other_native:
        other, _ = run(args.other_native, batch)
        if native != other:
            raise ValueError('threading mode changed the raw native output')
        results['identical_native_rows'] = len(other)
    args.output.write_text(json.dumps(results, indent=2, sort_keys=True) + '\n')
    for name, group in groups.items():
        print(name, dict(group), peaks[name])
    if args.timings:
        data = {k: dict(count=len(v), median_ns=list(map(statistics.median, zip(*v))))
                for k, v in times.items()}
        args.timings.write_text(json.dumps(data, indent=2, sort_keys=True) + '\n')


if __name__ == '__main__':
    main()
