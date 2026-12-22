"""Compare signed extents, projected boxes, strict plane tests and section overhang."""

import argparse
from collections import Counter
from fractions import Fraction
import hashlib
import json
import math
from pathlib import Path
import random
import struct
import subprocess


def cases(count, seed):
    rng = random.Random(seed)
    profiles = [
        [(0, 0), (1, 0), (0, 1)],
        [(0, 0), (1, 0), (1, .25), (.25, .25), (.25, 1), (0, 1)],
        [(0, 0), (1, .5), (.5, 1.5), (-.5, 1)],
        [(0, 0), (1, 0), (1, 1), (.75, 1), (.75, .5), (.25, .5), (.25, 1), (0, 1)],
    ]
    for index in range(count):
        x, y, z, *at = (rng.randrange(-1024, 1024) / 16 for _ in range(6))
        w, d, h = (rng.randrange(1, 512) / 8 for _ in range(3))
        kind = index % 8
        if kind < 4:
            points = [(x, y), (w, d)]
            outline = [(x, y), (x + w, y), (x + w, y + d), (x, y + d)]
        else:
            points = outline = [(x + a*w, y + b*d) for a, b in profiles[kind - 4]]
        direction = [rng.randrange(-999, 1000) for _ in range(3)]
        cutoff = rng.randrange(-128, 128) / 8
        if (index // 8) % 5 == 0:
            axis = (index // 40) % 3
            direction = [0, 0, 0]
            direction[axis] = (1 if index % 2 else -1) * (index + 1)
            at = [x, y, z]
            cutoff = [w, d, h][axis] if index % 2 else 0.
        elif kind == 7 and (index // 8) % 5 == 2:
            at = [x - 1., y, z]
            direction = [1, 0, 0]
            cutoff = w
        elif (index // 8) % 5 == 1:
            at = [x, y, z]
            direction = [1, 1, 0]
            cutoff = .75 * (w + d) / math.sqrt(2.)
        elif not any(direction):
            direction[0] = 1
        vertices = [(a, b, c) for a, b in outline for c in (z, z+h)]
        row = [len(points), z, h, *(v for p in points for v in p), *at, *direction, cutoff]
        yield row, vertices, at, direction, cutoff


def exact_past(vertices, at, direction, cutoff):
    """Compare a signed support with the cutoff without rounding a square root."""
    support = max(sum((Fraction(x)-Fraction(y))*d for x, y, d in zip(p, at, direction))
                  for p in vertices)
    if (support < 0) != (cutoff < 0):
        return support >= 0
    square = Fraction(cutoff)**2 * sum(d*d for d in direction)
    return support**2 < square if support < 0 else support**2 > square


def normal_angles(vertices, direction):
    """Construct outward normals independently from the counterclockwise section."""
    loop = vertices[::2]
    normals = [(0., 0., 1.), (0., 0., -1.)]
    for p, q in zip(loop, loop[1:]+loop[:1]):
        normals.append((q[1]-p[1], p[0]-q[0], 0.))
    for a in normals:
        cross = [a[i-2]*direction[i-1]-a[i-1]*direction[i-2] for i in range(3)]
        yield math.atan2(math.hypot(*cross), math.fsum(x*y for x, y in zip(a, direction)))


def run(program, lines, width):
    data = ''.join(' '.join(map(str, row)) + '\n' for row in lines)
    result = subprocess.check_output([program], input=data, text=True)
    values = [list(map(float, line.split())) for line in result.splitlines()]
    if len(values) != len(lines) or any((width and len(row) != width) or not all(map(math.isfinite, row))
                                        for row in values):
        raise ValueError(('invalid output', program))
    return values


def pack(row):
    return struct.pack(f'<{len(row)}d', *row)


def digest(rows):
    return hashlib.sha256(b''.join(map(pack, rows))).hexdigest()


def compare(args):
    fixtures = list(cases(args.count, args.seed))
    rust = run(args.rust, [v[0] for v in fixtures], 0)
    lines = [f[0] + r[:6] for f, r in zip(fixtures, rust)]
    native = run(args.native, lines, 0)
    if args.parallel and digest(run(args.parallel, lines, 0)) != digest(native):
        raise ValueError('parallel build differs')
    if args.sanitized and digest(run(args.sanitized, lines, 0)) != digest(native):
        raise ValueError('sanitized build differs')
    reference = run(args.reference, [row for row in lines if row[0] == 2], 3)
    original = iter(reference)
    stats = Counter()
    errors = {}
    examples = {}

    def check(key, a, b, index):
        if pack(a) != pack(b):
            stats[key] += 1
            errors[key] = max(errors.get(key, 0.), max(abs(x-y) for x, y in zip(a, b)))
            examples.setdefault(key, [index, a, b])

    def facts(data):
        n = int(data[3])
        if n < 4 or len(data) != 4 + 5*n:
            raise ValueError('inconsistent face counts')
        return sorted(data[i:i+5] for i in range(4, len(data), 5))

    for i, (f, row, sc) in enumerate(zip(fixtures, native, rust)):
        source, vertices, at, direction, cutoff = f
        lo, hi, a, b, over, past = row[:6]
        stats['bodies'] += 1
        check('direction', row[:2], row[6:8], i)
        check('rust_levels', row[:2], sc[6:8], i)
        check('rust_box', row[2:4], sc[8:10], i)
        check('rust_reach', row[4:5], sc[10:11], i)
        check('rust_past', row[5:6], sc[11:12], i)
        check('rust_pull_plane', row[8:12], sc[12:16], i)
        end = 16 + int(sc[15])*5
        faces, rust_faces = facts(row[8:]), facts(sc[12:end])
        raw = sc[end+1:]
        if len(raw) != 3*int(sc[end]) or len(raw) != 3*len(vertices):
            raise ValueError('different vertex count')
        recorded = [raw[j:j+3] for j in range(0, len(raw), 3)]
        vertex_gap = max(min(math.dist(p, q) for q in vertices) for p in recorded)
        errors['source_vertices'] = max(vertex_gap, errors.get('source_vertices', 0.))
        stats['different_vertices'] += vertex_gap > 0.
        if vertex_gap > 1.e-10:
            raise ValueError('different source geometry')
        if past != sc[11]:
            stats['past_with_changed_vertices'] += vertex_gap > 0.
        if pack(row[:2]) != pack(sc[6:8]):
            stats['levels_with_changed_vertices'] += vertex_gap > 0.
        if len(faces) != len(rust_faces):
            raise ValueError('different topology')
        stats['faces'] += len(faces)
        stats['on_plane'] += int(row[8])
        for actual, expected in zip(faces, rust_faces):
            check('rust_pull_class', actual[:3], expected[:3], i)
            check('rust_angles', actual[3:], expected[3:], i)
            stats['overhangs'] += int(actual[1])
            stats['shared_planar_faces'] += actual[2] > 1
            if not 0. <= actual[3] <= actual[4] <= math.pi:
                raise ValueError(('angle interval', i))
        angles = sorted(normal_angles(vertices, direction))
        intervals = sorted(face[3:] for face in faces)
        if len(intervals) != len(angles):
            raise ValueError(('unexpected face count', i))
        for angle, (lower, upper) in zip(angles, intervals):
            if not lower <= angle <= upper:
                raise ValueError(('normal outside interval', i, lower, angle, upper))
        if i % 8 == 7 and (i // 8) % 5 == 2:
            stats['slot_pulls'] += 1
            stats['slot_overhangs'] += any(face[1] for face in faces)
        if source[0] == 2:
            stats['native_boxes'] += 1
            nv = next(original)
            check('smlib_levels', row[:2], nv[:2], i)
            check('smlib_reach', row[4:5], nv[2:], i)
            check('smlib_direction', row[6:8], nv[:2], i)
            stats['rust_box_signed_zero'] += (pack(row[:2]) != pack(sc[6:8]) and row[:2] == sc[6:8])
        length = math.hypot(*direction)
        z = [math.fsum((v-o)*n for v, o, n in zip(p, at, direction)) / length for p in vertices]
        gap = max(abs(min(z) - lo), abs(max(z) - hi), abs(max(0., max(z)) - over))
        errors['geometry'] = max(gap, errors.get('geometry', 0.))
        if gap > 1.e-10 or a > lo + 1.e-10 or b < hi - 1.e-10 or lo > hi or over < 0.:
            raise ValueError(('invalid levels', i, row, z))
        if past != sc[11]:
            stats['past_at_threshold'] += abs(max(z) - cutoff) < 1.e-10
        expected = exact_past(vertices, at, direction, cutoff)
        stats['exact_native_past_errors'] += past != expected
        stats['exact_rust_past_errors'] += sc[11] != expected
        if past != expected:
            raise ValueError(('invalid plane test', i, row, z))
        stats['loose_world_box'] += b - hi > 1.e-10 or lo - a > 1.e-10
        stats['box_past_body_behind'] += b > cutoff and not past
    if stats['slot_pulls'] != stats['slot_overhangs']:
        raise ValueError('missed slot overhang')
    return dict(smlib='3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5',
                solidcraft='2e34587e1c246dbce92b509ae07a7022344798c8', seed=args.seed, counts=stats, max_error=errors, first_difference=examples,
                input_sha256=digest(lines), native_sha256=digest(native),
                rust_sha256=digest(rust), reference_sha256=digest(reference),
                parallel=bool(args.parallel), sanitized=bool(args.sanitized))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('native', 'reference', 'rust', 'report'):
        parser.add_argument(name, type=Path)
    parser.add_argument('--parallel', type=Path)
    parser.add_argument('--sanitized', type=Path)
    parser.add_argument('--count', type=int, default=8192)
    parser.add_argument('--seed', type=int, default=297151)
    args = parser.parse_args()
    if args.count < 8:
        parser.error('at least eight fixtures are required')
    result = compare(args)
    print(result['counts'], result['max_error'])
    args.report.write_text(json.dumps(result, indent=2, allow_nan=False) + '\n')
    if result['first_difference']:
        raise SystemExit(1)


if __name__ == '__main__':
    main()
