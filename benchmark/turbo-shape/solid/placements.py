"""Compare held-body maps with the unmodified scale-aware SMLib entry point."""

import argparse
import hashlib
import json
import math
from pathlib import Path
import random
from statistics import median
import struct
import subprocess

import balls


def scalar(bits):
    return struct.unpack('d', struct.pack('Q', int(bits)))[0]


def records():
    rng = random.Random(76135)
    for i in range(100000):
        rows = [0. if i % 3 == 0 and k > j else rng.uniform(-4., 4.)
                for j in range(3) for k in range(3)]
        yield 'svd', [0.] * 3 + rows + [0.] * 3
    for i in range(2048):
        side = (1., 10., 256., .1)[i % 4]
        dims = [side * rng.uniform(.7, 2.) for _ in range(3)]
        turn, tilt = [rng.uniform(-math.pi, math.pi) for _ in range(2)]
        a, b = math.cos(turn), math.sin(turn)
        c, d = math.cos(tilt), math.sin(tilt)
        x, y, z = [a, b, 0.], [-b*c, a*c, d], [b*d, -a*d, c]
        shift = [side * rng.uniform(-2., 2.) for _ in range(3)]
        yield 'move', dims + x + y + z + shift
        scale = [rng.uniform(.45, 2.) for _ in range(3)]
        yield 'scale', dims + [v * s for s, row in zip(scale, (x, y, z)) for v in row] + shift
        yield 'mirror', dims + [-v for v in x] + y + z + shift
        shear = rng.uniform(-.8, .8)
        yield 'shear', dims + x + [u + shear*v for u, v in zip(y, x)] + z + shift
        yield 'mixed', dims + [-v for v in x] + y + [u + shear*v for u, v in zip(z, y)] + shift


def round_cases(local, original):
    """Retain refusals and original integration failures alongside valid placements."""
    transforms = {
        'move': [.6, .8, 0, -.8, .6, 0, 0, 0, 1],
        'mirror': [-1, 0, 0, 0, 1, 0, 0, 0, 1],
        'scale': [2, 0, 0, 0, 1, 0, 0, 0, 1],
        'shear': [1, 0, 0, .5, 1, 0, 0, 0, 1],
    }
    labels = {shape + '_' + name: [key, 0, 0, *axes, 2, 3, 6]
              for shape, key in [('ball', -1), ('cylinder', -2)]
              for name, axes in transforms.items()}
    raw = balls.encode(labels.values())
    report = {}
    for kind, exe in [('native', local), ('smlib', original)]:
        rows = balls.replay(exe, raw, '')
        for label, row in zip(labels, rows, strict=True):
            values = list(map(int, row.split()))
            assert len(values) == (5 if values[0] else 2)
            assert values[:2] == [1, 1], (kind, label, values)
            report.setdefault(label, {})[kind] = values
    return report


def oblique_rows(seed, cylinder):
    """Vary the frame while keeping the absolute determinant equal to one in exact arithmetic."""
    rng = random.Random(seed)
    for i in range(1024):
        row = balls.make(rng, 10 * i + 6)
        if i % 3 != 1:
            row[4:7] = [-v for v in row[4:7]]
        if i % 3 != 0:
            shear = rng.uniform(-.75, .75)
            row[7:10] = [x + shear*y for x, y in zip(row[7:10], row[4:7])]
        if cylinder:
            row[13:16] = [rng.uniform(-10., 10.) for _ in range(3)]
            row = [-2., 0., 0., *row[4:]]
        yield ('mirror', 'shear', 'mixed')[i % 3], row


def oblique(local, original, cylinder):
    """Compare the full ball records and retain original cylinder mass discrepancies."""
    seed = 1122 if cylinder else 617382
    data = list(oblique_rows(seed, cylinder))
    raw = balls.encode(row for _, row in data)
    left = balls.replay(local, raw, '' if cylinder else '--held-mesh')
    right = balls.replay(original, raw, '')
    groups = {}
    for (kind, inputs), x, y in zip(data, left, right, strict=True):
        stats = groups.setdefault(kind, dict(count=0, equal=0))
        stats['count'] += 1
        a, b = x.split(), y.split()
        if not cylinder:
            assert len(a) == len(b) == 242 and a[:6] == b[:6] == b'1 1 1 2 0 1'.split()
            stats['sphere_tags'] = stats.get('sphere_tags', 0) + int(a[6])
            a, b = [[float(v).hex() for v in record] for record in (a, b)]
        else:
            assert len(a) == len(b) == 5 and a[:3] == b[:3] == b'1 1 1'.split()
            for j, field in [(3, 'area'), (4, 'volume')]:
                native, ref = scalar(a[j]), scalar(b[j])
                assert 0. < native < math.inf and 0. < ref < math.inf
                error = abs(native - ref) / ref
                key = field + '_max_relative'
                if error > stats.get(key, -1.):
                    stats[key] = error
                    stats[field + '_worst'] = dict(inputs=inputs, native=int(a[j]), smlib=int(b[j]))
                stats[field + '_equal'] = stats.get(field + '_equal', 0) + int(a[j] == b[j])
            for label, bits in [('native', a[4]), ('smlib', b[4])]:
                error = abs(scalar(bits) / (16. * math.pi) - 1.)
                key = label + '_volume_vs_exact'
                stats[key] = max(error, stats.get(key, 0.))
        stats['equal'] += int(a == b)
        if a != b and 'first_difference' not in stats:
            stats['first_difference'] = inputs
    return dict(seed=seed, sha256=hashlib.sha256(raw).hexdigest(), groups=groups)


def spheres(native, reference):
    rng = random.Random(76135)
    result = dict(count=4096, equal=0, fields=242)
    for start in range(0, result['count'], 128):
        inputs = [balls.make(rng, i) for i in range(start, start+128)]
        raw = balls.encode(inputs)
        left = balls.replay(native, raw, '--held')
        right = balls.replay(reference, raw, '')
        for row, x, y in zip(inputs, left, right, strict=True):
            a, b = [[float(v).hex() for v in record.split()] for record in (x, y)]
            if len(a) == 242 and a == b:
                result['equal'] += 1
            elif 'first_difference' not in result:
                result['first_difference'] = row
    return result


def mixed_scales(native, reference):
    """Hold out nonuniform scales followed by three shears in rotated coordinates."""
    result = dict(count=10000, seed=428151, equal=0, fields=242)
    rng = random.Random(result['seed'])
    digest = hashlib.sha256()
    output = hashlib.sha256()
    for start in range(0, result['count'], 250):
        rows = []
        for i in range(start, start + 250):
            row = balls.make(rng, 10*i + 9)
            if i % 2:
                row[4:7] = [-v for v in row[4:7]]
            for j, k in [(7, 4), (10, 4), (10, 7)]:
                shear = rng.uniform(-.55, .55)
                row[j:j+3] = [x + shear*y for x, y in zip(row[j:j+3], row[k:k+3])]
            rows.append(row)
        raw = balls.encode(rows)
        digest.update(raw)
        left = balls.replay(native, raw, '--held-mesh')
        right = balls.replay(reference, raw, '')
        for row, x, y in zip(rows, left, right, strict=True):
            output.update(y + b'\n')
            if x == y and len(x.split()) == result['fields']:
                result['equal'] += 1
            elif 'first_difference' not in result:
                result['first_difference'] = row
    result.update(sha256=digest.hexdigest(), smlib_sha256=output.hexdigest())
    return result


def construction_times(native, reference, path):
    """Measure direct construction only after checking the same inputs and render meshes."""
    rows = list(oblique_rows(617382, False))
    report = {}
    for group in ('mirror', 'shear', 'mixed'):
        data = balls.encode(row for name, row in rows if name == group)
        count = data.count(b'\n')
        records = balls.replay(native, data, '--mesh')
        if (len(records) != count or any(len(r.split()) != 242 for r in records) or
                records != balls.replay(reference, data, '')):
            raise ValueError(('direct placement', group))
        samples = {'native': [], 'smlib': []}
        programs = [('native', native), ('smlib', reference)]
        for turn in range(8):
            for key, exe in programs:
                times = [tuple(map(int, r.split())) for r in balls.replay(exe, data, '--time')]
                if len(times) != count or any(valid != 1 or ns <= 0 for ns, valid in times):
                    raise ValueError(('timing', group, key))
                if turn:
                    samples[key].append(sum(ns for ns, _ in times))
            programs.reverse()
        medians = {key: median(values) for key, values in samples.items()}
        report[group] = dict(input_sha256=hashlib.sha256(data).hexdigest(), count=count,
                             times_ns=samples, median_ns=medians,
                             ratio=medians['smlib'] / medians['native'])
    path.write_text(json.dumps(report, indent=2, sort_keys=True) + '\n')


def compare(local, original, native_ball, original_ball, output, timings=None):
    data = list(records())
    text = ''.join(' '.join(map(str, values)) + '\n' for _, values in data).encode()
    report = {'sha256': hashlib.sha256(text).hexdigest(), 'groups': {}}
    samples = report['groups']
    for start in range(0, len(data), 8192):
        chunk = data[start:start + 8192]
        raw = ''.join(' '.join(map(str, values)) + '\n' for _, values in chunk).encode()
        rows = [subprocess.run([exe], input=raw, stdout=subprocess.PIPE, check=True).stdout.splitlines()
                for exe in (local, original)]
        for (kind, inputs), ts, sm in zip(chunk, *rows, strict=True):
            stats = samples.setdefault(kind, dict(count=0, equal=0))
            stats['count'] += 1
            if kind == 'svd':
                assert len(ts.split()) == len(sm.split()) == 22
                stats['equal'] += int(ts == sm)
                continue
            left, right = ts.split(), sm.split()
            if len(left) != 53 or len(right) != 52:
                raise ValueError((kind, inputs, ts, sm))
            assert int(left[52]) == int(kind == 'move')
            equal = left[:50] == right[:50]
            stats['equal'] += int(equal)
            if not equal and 'first_difference' not in stats:
                stats['first_difference'] = inputs
            for label, indices in [('topology', range(5)), ('vertices', [i for i in range(5,37) if (i-5)%4 != 3]),
                                   ('zones', [*range(8,37,4), *range(37,49)])]:
                stats[label] = stats.get(label, 0) + int(all(left[i] == right[i] for i in indices))
            assert left[:5] == [b'1', b'1', b'8', b'12', b'6'] and left[49] == b'1'
            if right[49] != b'1':
                stats['unmeasured'] = stats.get('unmeasured', 0) + 1
                continue
            for i, label in [(50, 'area'), (51, 'volume')]:
                a, b = scalar(left[i]), scalar(right[i])
                assert a > 0 and b > 0
                stats[label+'_equal'] = stats.get(label+'_equal', 0) + int(left[i] == right[i])
                error = abs(a-b) / b
                stats[label+'_max_relative'] = max(stats.get(label+'_max_relative', 0.), error)
    report['round'] = round_cases(local, original)
    report['balls'] = spheres(native_ball, original_ball)
    report['oblique_balls'] = oblique(native_ball, original_ball, False)
    report['oblique_cylinders'] = oblique(local, original, True)
    report['mixed_scales'] = mixed_scales(native_ball, original_ball)
    output.write_text(json.dumps(report, indent=2, sort_keys=True) + '\n')
    print(output, hashlib.sha256(output.read_bytes()).hexdigest())
    for kind, stats in samples.items():
        assert stats['count'] == stats['equal'], kind
        if kind != 'svd':
            assert 'unmeasured' not in stats
            assert max(stats['area_max_relative'], stats['volume_max_relative']) < 1.e-12
    for stats in report['oblique_balls']['groups'].values():
        assert stats['count'] == stats['equal'], stats.get('first_difference')
    for stats in report['oblique_cylinders']['groups'].values():
        assert stats['native_volume_vs_exact'] < 1.e-9
    assert report['mixed_scales']['equal'] == report['mixed_scales']['count']
    assert report['balls']['equal'] == report['balls']['count']
    if timings:
        construction_times(native_ball, original_ball, timings)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('local', type=Path)
    parser.add_argument('original', type=Path)
    parser.add_argument('native_ball', type=Path)
    parser.add_argument('original_ball', type=Path)
    parser.add_argument('output', type=Path)
    parser.add_argument('--timings', type=Path, help='Optional direct Ball construction timing report')
    compare(**vars(parser.parse_args()))
