"""Audit held edits against native SMLib, with independent solids and SolidCore as controls."""

import argparse
from collections import Counter, defaultdict
from concurrent.futures import ThreadPoolExecutor
from hashlib import sha256
from itertools import product
import json
from math import hypot, isfinite, pi
from pathlib import Path
import random
import struct
import subprocess

import blends

SEED = 305913
STEPS = ((1, 0, 0), (-1, 0, 0), (0, 1, 0), (0, -1, 0), (0, 0, 1), (0, 0, -1))


def cells(box):
    return set(product(*(range(x, x + w) for x, w in zip(box[:3], box[3:]))))


def reference(kind, boxes):
    """Integrate occupied unit cubes, counting only exposed squares."""
    left, *others = map(cells, boxes)
    if kind == 12:
        left -= others[0]
    elif kind == 13:
        left &= others[0]
    else:
        left.update(*others)
    if not left:
        return None, 0
    volume = len(left)
    center = tuple(sum(p[j] for p in left) / volume + .5 for j in range(3))
    count = area = 0
    unseen = left.copy()
    while unseen:
        count += 1
        stack = [unseen.pop()]
        while stack:
            x, y, z = stack.pop()
            for u, v, w in STEPS:
                p = x + u, y + v, z + w
                if p not in left:
                    area += 1
                elif p in unseen:
                    unseen.remove(p)
                    stack.append(p)
    return (area, volume, *center), count


def cases(n):
    for name, data, expected in blends.cases(n, None):
        yield name, data, expected, 1
    rng = random.Random(SEED)
    for i in range(n):
        x, y, z = (rng.randint(-50, 50) for _ in range(3))
        w, h = rng.randint(3, 7), rng.randint(2, 5)
        kind = 10 + i % 4
        if kind == 10:
            k = rng.randint(4, 11)
            pattern = i // 4 % 5
            if pattern == 0:
                name = 'bridge'
                boxes = [(x + 2*j, y, z, 3, w, h) for j in range(k)]
            elif pattern == 1:
                name = 'hub'
                boxes = [(x + 3*j, y+1, z, 2, w, h) for j in range(k)]
                boxes.append((x, y, z, 3*k, 2, h))
            elif pattern == 2:
                name = 'islands'
                boxes = [(x + 6*j + a, y, z, 2, 2, 2)
                         for j in range(16) for a in (0, 1)]
            elif pattern == 3:
                name = 'duplicate'
                boxes = [(x, y, z, w, 3, h)] * 3
            else:
                name = 'face_contact'
                boxes = [(x + 2*j, y, z, 2, w, h) for j in range(k)]
            rng.shuffle(boxes)
        else:
            name = ('union', 'cut', 'intersection')[kind-11]
            a = (x, y, z, w, w, h)
            b = ((x+1, y+1, z+1, w, w, h),
                 (x+1, y, z, 1, w, h),
                 (x+w, y, z, w, w, h),
                 (x+2*w, y, z, w, w, h),
                 a, (x+1, y+1, z, w, w, h))[i // 4 % 6]
            boxes = [a, b]
        data = (kind, len(boxes), *(v for b in boxes for v in b))
        yield name, ' '.join(map(str, data)), *reference(kind, boxes)
    for i in range(n // 5):
        r, h = rng.uniform(2., 8.), rng.uniform(3., 12.)
        d, t = rng.uniform(.1, .45)*r, rng.uniform(.1, .7)*h
        sign = (-1, 1)[i % 2]
        area = pi*(2*r*(h-t) + r*r + (r-d)**2 + (2*r-d)*hypot(d, t))
        removed = pi*d*t*(r-d/3)
        offset = t*(r/3-d/12)/(r-d/3)
        full = pi*r*r*h
        center = (full*h/2 - removed*(h-offset if sign > 0 else offset))/(full-removed)
        data = (14, r, h, d, t, sign)
        yield 'end', ' '.join(map(str, data)), (area, full-removed, 0., 0., center), 1


def run(binary, rows, *flags):
    data = ''.join(f'{i} {row[1]}\n' for i, row in rows.items())
    process = subprocess.run([binary, *flags], input=data, capture_output=True, text=True)
    if process.returncode:
        raise RuntimeError((binary, process.returncode, process.stderr[-1000:], process.stdout[-160:]))
    result = {}
    for line in process.stdout.splitlines():
        index, *values = line.split()
        if len(values) not in (1, 8, 9) and not (len(values) > 9 and
                rows[int(index)][0] in ('chamfer', 'rim', 'torus')):
            raise ValueError(line)
        result[int(index)] = values
    if len(process.stdout.splitlines()) != len(rows) or list(result) != list(rows):
        raise ValueError('missing, repeated or reordered records')
    return result


def error(a, b):
    if len(a) != len(b) or not all(map(isfinite, (*a, *b))):
        raise ValueError('invalid physical properties')
    return max(abs(x-y)/max(1., abs(y)) for x, y in zip(a, b))


def compare(a, b):
    if len(a) == 1 or len(b) == 1:
        return 'both_' + a[0] if a == b else 'status', None
    x, y = [tuple(map(float, p[3:8])) for p in (a, b)]
    delta = error(x, y)
    if a[:3] != b[:3]:
        return 'topology', delta
    if struct.pack('5d', *x) == struct.pack('5d', *y):
        return 'bits', delta
    return ('within' if delta <= 1.e-7 else 'numeric'), delta


def audit(rows, native, other):
    groups = defaultdict(Counter)
    examples = {}
    for i, values in other.items():
        name = rows[i][0]
        key, delta = compare(native[i], values)
        info = groups[name]
        info[key] += 1
        if delta is not None:
            info['max_scaled_error'] = max(info['max_scaled_error'], delta)
            info['outside'] += delta > 1.e-7
        if key in ('status', 'topology', 'numeric', 'within'):
            examples.setdefault(key, [i, rows[i][1], native[i][:9], values[:8]])
    return dict(sorted(groups.items())), examples


def segments(values, leading):
    """Decode each undirected segment without using reference vertex numbers."""
    coords = tuple(map(float, values[leading:]))
    if len(coords) != 6 * int(values[1]) or not all(map(isfinite, coords)):
        raise ValueError('missing or invalid segment')
    return [(coords[j:j+3], coords[j+3:j+6]) for j in range(0, len(coords), 6)]


def check_edges(native, other):
    """Require bijective vertex matching and identical incidence including multiplicity."""
    native_edges = segments(native, 9)
    ref_edges = segments(other, 8)
    left = {p for e in native_edges for p in e}
    right = {p for e in ref_edges for p in e}
    if not len(left) == len(right) == int(other[0]) == int(native[0]):
        raise ValueError('coincident or missing vertices')
    mapping = {}
    worst = 0.
    for p in left:
        distances = [(max(abs(a-b) for a, b in zip(p, q)), q) for q in right]
        [(distance, q)] = [match for match in distances if match[0] <= 1.e-8]
        mapping[p] = q
        worst = max(worst, distance)
    if len(set(mapping.values())) != len(right):
        raise ValueError('ambiguous vertex map')
    if Counter(frozenset((mapping[a], mapping[b])) for a, b in native_edges) != Counter(
            frozenset(edge) for edge in ref_edges):
        raise ValueError('different edge connectivity')
    exact = all(struct.pack('3d', p[0], p[1], p[2]) == struct.pack('3d', *q)
                for p, q in mapping.items())
    return worst, exact, len(left), len(native_edges)


def turn_graph(values, start):
    """Use elevation to identify the distinct stations of the round cylinder fixtures."""
    nv, ne, nf = map(int, values[:3])
    it = iter(values[start:])
    points = [tuple(float(next(it)) for _ in range(3)) for _ in range(nv)]
    order = sorted(range(nv), key=lambda i: points[i][2])
    if not all(points[a][2] < points[b][2] for a, b in zip(order, order[1:])):
        raise ValueError('coincident stations')
    labels = {p: i for i, p in enumerate(order)}
    endpoints = [(labels[int(next(it))], labels[int(next(it))]) for _ in range(ne)]
    expected = [(i, i) for i in range(nv)] + [(i, i+1) for i in range(nv-1)]
    if sorted((min(a, b), max(a, b)) for a, b in endpoints) != sorted(expected):
        raise ValueError('invalid circular edge or meridian')
    faces, seen = [], Counter()
    for _ in range(nf):
        loop = []
        for _ in range(int(next(it))):
            use = int(next(it))
            if not 1 <= abs(use) <= ne:
                raise ValueError('unlisted use')
            seen[use] += 1
            a, b = endpoints[abs(use)-1]
            if use < 0:
                a, b = b, a
            loop.append((a, b, (1 if use > 0 else -1) if a == b else 0))
        if not all(p[1] == q[0] for p, q in zip(loop, loop[1:]+loop[:1])):
            raise ValueError('broken loop')
        faces.append(min(tuple(loop[i:] + loop[:i]) for i in range(len(loop))))
    if next(it, None) is not None or seen != Counter(i for i in range(-ne, ne+1) if i):
        raise ValueError('unpaired uses')
    return [points[i] for i in order], sorted(faces)


def check_turns(batch, native, other):
    """Compare directed cycles after relabelling vertices, independent of the first use."""
    result = defaultdict(Counter)
    for i, row in other.items():
        name = batch[i][0]
        if name not in ('rim', 'torus'):
            continue
        a, left = turn_graph(native[i], 9)
        b, right = turn_graph(row, 8)
        if left != right:
            raise ValueError(('different oriented rim loops', i, left, right))
        group = result[name]
        group.update(cases=1, vertices=len(a), edges=int(row[1]), faces=len(left))
        peak = max(abs(x-y) for p, q in zip(a, b) for x, y in zip(p, q))
        group['max_coordinate_error'] = max(peak, group['max_coordinate_error'])
        group['outside_1e-8'] += peak > 1.e-8
    return dict(result)


def digest(rows):
    text = ''.join(f"{i} {' '.join(row)}\n" for i, row in rows.items())
    return sha256(text.encode()).hexdigest()


def verify(rows, native):
    peak = 0.
    for i, (name, data, expected, count) in rows.items():
        values = native[i]
        if not count:
            if values != ['empty']:
                raise ValueError((i, 'expected empty', data))
            continue
        if len(values) < 9 or int(values[8]) != count:
            raise ValueError((i, name, data, values))
        delta = error(tuple(map(float, values[3:8])), expected)
        if delta > 1.e-8:
            raise ValueError((i, name, data, delta))
        peak = max(peak, delta)
    return peak


def check_reference(rows, native, other):
    totals = Counter()
    worst = 0.
    for i, values in other.items():
        if rows[i][0] != 'chamfer':
            continue
        delta, bits, vertices, edges = check_edges(native[i], values)
        worst = max(worst, delta)
        totals.update(cases=1, vertex_bits=int(bits), vertices=vertices, edges=edges)
    return dict(totals, max_coordinate_error=worst)


def report(args):
    rows = dict(enumerate(cases(args.count), 1))
    sweep = {i: (*row, 1) for i, row in enumerate(blends.cases(4095, 'chamfer'), 1)}
    results = dict(seed=SEED, blend_seed=blends.SEED)
    for label, batch in [('mixed', rows), ('subsets', sweep)]:
        cpp = run(args.local, batch)
        rims = {i: row for i, row in batch.items() if row[0] == 'rim'}
        ideal = run(args.local, rims, '--analytic-rims') if rims else {}
        stats = dict(count=len(batch), input_sha256=digest({i: [r[1]] for i, r in batch.items()}),
                     output_sha256=digest(cpp), max_analytic_error_with_ideal_rims=verify(batch, cpp | ideal))
        stats['replays'] = len(args.replay)
        direct = {i: r for i, r in batch.items() if int(r[1].split()[0]) in
                  (0, 1, 2, 5, 6, 7, 10, 11, 12, 13)}
        sm = parallel_reference(args.smlib, direct, args.jobs)
        if rims:
            stats['analytic_rims'] = dict(cases=len(rims), low_level_max=verify(rims, ideal))
            for name, values in [('public', cpp), ('smlib', sm)]:
                if name == 'public' and any(int(cpp[i][8]) != row[3] for i, row in rims.items()):
                    raise ValueError('unexpected public rim body count')
                residuals = [error(tuple(map(float, values[i][3:8])), row[2]) for i, row in rims.items()]
                stats['analytic_rims'][name] = dict(max_error=max(residuals),
                                                    outside_1e_8=sum(v > 1.e-8 for v in residuals))
        stats['smlib_sha256'] = digest(sm)
        stats['smlib_cases'] = len(sm)
        stats['smlib'], stats['smlib_examples'] = audit(batch, cpp, sm)
        stats['chamfer_graph'] = check_reference(batch, cpp, sm)
        for name, counts in stats['smlib'].items():
            if counts['status'] or counts['topology']:
                raise RuntimeError(('unexpected SMLib topology or status', name, counts))
            if name not in ('round', 'chord', 'torus') and counts['outside']:
                raise RuntimeError(('unexpected SMLib geometry', name, counts))
        if label == 'mixed':
            stats['periodic'] = check_turns(batch, cpp, sm)
            rb = {i: row for i, row in batch.items() if int(row[1].split()[0]) < 10}
            ro = {i: row for i, row in batch.items() if i not in rb}
            rust = run(args.solidcore, rb, '--blend-trial') | run(args.solidcore, ro)
            stats['solidcore'], stats['solidcore_examples'] = audit(batch, cpp, rust)
        for replay in args.replay:
            if cpp != run(replay, batch):
                raise RuntimeError(('non-identical replay', replay, label))
        results[label] = stats
    return results


def parallel_reference(binary, rows, jobs):
    """Each worker owns one isolated reference process with its own SMLib context."""
    items = list(rows.items())
    size = (len(items) + jobs - 1) // jobs
    parts = [dict(items[i:i+size]) for i in range(0, len(items), size)]
    with ThreadPoolExecutor(max_workers=jobs) as pool:
        return {i: row for part in pool.map(lambda p: run(binary, p), parts)
                for i, row in part.items()}


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ('local', 'smlib', 'solidcore', 'output'):
        parser.add_argument(key, type=Path)
    parser.add_argument('--replay', type=Path, action='append', default=[])
    parser.add_argument('--count', type=int, default=1000)
    parser.add_argument('--jobs', type=int, default=4)
    options = parser.parse_args()
    if options.count < 10 or options.jobs < 1:
        parser.error('need count >= 10 and jobs >= 1')
    result = report(options)
    options.output.write_text(json.dumps(result, indent=2, sort_keys=True)+'\n')
    for label, stats in result.items():
        if isinstance(stats, dict):
            print(label, stats['count'], stats['smlib_cases'], stats['chamfer_graph'])
