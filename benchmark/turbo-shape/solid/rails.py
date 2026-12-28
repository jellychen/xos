"""Compare native SMLib linear generator records and independently traced cylinder chamfers."""

from concurrent.futures import ThreadPoolExecutor
from hashlib import sha256
from math import dist, isfinite
from pathlib import Path
import argparse
import json
import struct
import subprocess

import blends
import operations


def run(binary, data, *options):
    result = subprocess.run([binary, *options], input=data, text=True, capture_output=True,
                            timeout=240, check=True)
    return result.stdout, result.stderr


def dimensions(rows):
    """Supply only dimensions and the selected end, never a reference trace or a pole."""
    for _, row in rows:
        fields = row.split()
        if fields[0] != '6' or len(fields) != 7+4*int(fields[6]):
            raise ValueError('not a circular chamfer')
        for z in fields[9::4]:
            yield f'rim {fields[1]} {fields[3]} {fields[4]} {int(float(z) > 0.)}\n'


def observe(binary, rows):
    source = ''.join(f'{i} {row}\n' for i, row in rows)
    out, log = run(binary, source)
    basic = out.splitlines()
    if len(basic) != len(rows):
        raise ValueError('lost bodies')
    for (i, _), line in zip(rows, basic):
        fields = line.split()
        if int(fields[0]) != i or len(fields) < 10:
            raise ValueError(('native rejection', i))
    return out, log.splitlines(keepends=True)


def decode(line):
    label, *fields = line.split()
    if label != 'ruled':
        raise ValueError('not a ruled net')
    count = int(fields[1])
    data = list(map(float, fields))
    if (count < 4 or (count-1) % 3 or len(data) != 12+9*count or data[0] != 3 or
            data[count+6:count+12] != [1, 2, 0, 0, 1, 1] or not all(map(isfinite, data))):
        raise ValueError(('invalid dimensions', count))
    return data[:count+12], data[count+12:]


def compare(rows, args, sample):
    data = ''.join(dimensions(rows))
    traced, _ = run(args.local, data)
    for binary in args.replay:
        if run(binary, data)[0] != traced:
            raise ValueError(('different independent trace replay', binary))
    stats = dict(cases=len(rows), faces=data.count('\n'), input_sha256=sha256(data.encode()).hexdigest(),
                 controls=0, knots=0, identical_lifts=0, identical_traces=0,
                 max_knot_error=0., max_control_error=0., replays=len(args.replay))
    faces = traced.splitlines(keepends=True)
    if len(faces) != stats['faces']:
        raise ValueError('incomplete trace output')
    parts = [rows[i:i+32] for i in range(0, len(rows), 32)]
    offset = 0
    with ThreadPoolExecutor(max_workers=args.jobs) as pool:
        for batch, (out, records) in zip(parts, pool.map(lambda r: observe(args.observer, r), parts)):
            n = sum(1 for _ in dimensions(batch))
            if len(records) != 2*n or any(not s.startswith('contacts ') for s in records[::2]):
                raise ValueError('incomplete observation')
            if sample:
                plain = ''.join(f'{i} {row}\n' for i, row in batch)
                if run(args.original, plain)[0] != out:
                    raise ValueError('observer changed finished bodies')
            inputs = ''.join(records[::2])
            expected = records[1::2]
            for binary in [args.local, *args.replay]:
                if run(binary, inputs)[0] != ''.join(expected):
                    raise ValueError(('non-identical lift', binary, batch[0][0]))
            stats['identical_lifts'] += n
            for row in expected:
                a, b = decode(row)
                x, y = decode(faces[offset])
                if len(a) != len(x) or len(b) != len(y):
                    raise ValueError(('pole count', offset, len(a), len(x)))
                stats['controls'] += len(b)//4
                stats['knots'] += len(a)-4
                stats['max_knot_error'] = max(stats['max_knot_error'], max(abs(p-q) for p,q in zip(a,x)))
                stats['max_control_error'] = max(stats['max_control_error'],
                                                  max(abs(p-q) for p,q in zip(b,y)))
                stats['identical_traces'] += row == faces[offset]
                offset += 1
    if offset != len(faces) or max(stats['max_knot_error'], stats['max_control_error']) > 1.e-8:
        raise ValueError(('trace changed', stats))
    stats['mesh'] = mesh(data, args)
    stats['trims'] = trims(rows, args)
    if sample:
        stats['finished_faces'] = grid(rows, data, args)
    return stats


def curves(line, native):
    fields = iter(line.split())
    result = []
    for role in fields:
        if role not in ('wall', 'cap'):
            raise ValueError(('unknown support', role))
        tolerance = float(next(fields)) if native else None
        measure = float(next(fields))
        pair = []
        for name in ('edge', 'uv'):
            n = int(next(fields))
            knots = [float(next(fields)) for _ in range(n + 4)]
            poles = [float(next(fields)) for _ in range(4*n)]
            if (n < 4 or (n-1) % 3 or not all(map(isfinite, knots+poles)) or
                    not isfinite(measure) or measure < 0.):
                raise ValueError(('invalid trim', role, name))
            pair.append((knots, poles))
        result.append((role, pair[0][1][2], tolerance, measure, pair))
    return result


def check_trims(batch, native, traced, stats):
    lines = iter(traced.splitlines())
    output = native.splitlines()
    if len(output) != len(batch):
        raise ValueError('missing trim reports')
    for (i, row), record in zip(batch, output):
        key, fields = record.split(maxsplit=1)
        count = int(row.split()[6])
        a = sorted(curves(fields, True))
        b = sorted(c for _ in range(count) for c in curves(next(lines), False))
        if (int(key) != i or len(a) != 2*count or len(a) != len(b) or
                [s[0] for s in a] != ['cap']*count + ['wall']*count):
            raise ValueError(('trim count', i))
        for (role, z, tolerance, peak, expected), (other, h, _, gap, local) in zip(a, b):
            if role != other or abs(h-z) > 1.e-8 or not 0. < tolerance < float('inf'):
                raise ValueError(('trim level', i, role, z, h))
            entry = stats.setdefault(role, dict(pairs=0, identical_pairs=0, controls=0, knots=0,
                                               max_gap=0., max_gap_ratio=0., outside_zone=0,
                                               max_native_gap=0., max_gap_error=0., probes=0,
                                               max_edge_error=0., max_uv_error=0., max_knot_error=0.))
            entry['pairs'] += 1
            entry['probes'] += 7*((len(local[0][1])//4-1)//3)
            entry['max_native_gap'] = max(entry['max_native_gap'], peak)
            entry['max_gap_error'] = max(entry['max_gap_error'], abs(peak-gap))
            if abs(peak-gap) > 1.e-8:
                raise ValueError(('trim gap', i, role, peak, gap))
            entry['max_gap'] = max(entry['max_gap'], gap)
            entry['max_gap_ratio'] = max(entry['max_gap_ratio'], gap/tolerance)
            entry['outside_zone'] += gap > tolerance
            if gap > tolerance or peak > tolerance:
                raise ValueError(('outside native edge tolerance', i, role, gap, peak, tolerance))
            exact = True
            for name, (k, p), (u, q) in zip(('edge', 'uv'), expected, local):
                if len(k) != len(u) or len(p) != len(q):
                    raise ValueError(('trim dimensions', i, role, name))
                entry['knots'] += len(k)
                entry['controls'] += len(p)//4
                for key, x, y in [('max_knot_error', k, u), (f'max_{name}_error', p, q)]:
                    err = max(abs(l-r) for l, r in zip(x, y))
                    entry[key] = max(entry[key], err)
                    if err > 1.e-8:
                        raise ValueError(('trim mismatch', i, role, key, err))
                    if exact:
                        exact = struct.pack(f'{len(x)}d', *x) == struct.pack(f'{len(y)}d', *y)
            entry['identical_pairs'] += exact
    if next(lines, None) is not None:
        raise ValueError('extra local trims')


def trims(rows, args):
    """Compare complete spatial and UV curves against the original post-stitch body."""
    stats = {}
    for start in range(0, len(rows), 32):
        batch = rows[start:start+32]
        source = ''.join(f'{i} {row}\n' for i, row in batch)
        data = ''.join(dimensions(batch))
        native = run(args.original, source, '--trims')[0]
        traced = run(args.local, data, '--trims')[0]
        for binary in args.replay:
            if run(binary, data, '--trims')[0] != traced:
                raise ValueError(('different trim replay', binary))
        check_trims(batch, native, traced, stats)
    return stats


def mesh(data, args):
    """Require one annulus per cut and compare the welded topology checks on every build."""
    output = run(args.local, data, '--mesh')[0]
    for binary in args.replay:
        if run(binary, data, '--mesh')[0] != output:
            raise ValueError(('different mesh replay', binary))
    records = output.splitlines()
    if len(records) != data.count('\n'):
        raise ValueError('incomplete mesh replay')
    vertices = triangles = 0
    peak = 0.
    for row in records:
        v, t, error = row.split()
        if not (int(v) > 0 and int(t) > 0 and 0. <= float(error) <= .01):
            raise ValueError(row)
        vertices += int(v)
        triangles += int(t)
        peak = max(peak, float(error))
    return dict(vertices=vertices, triangles=triangles, max_deviation=peak)


def grid(rows, data, args):
    """Compare the final face of the unmodified reference body at corresponding normalized UV."""
    native = ''.join(f'{i} {row}\n' for i, row in rows)
    original = run(args.original, native, '--profiles')[0].splitlines()
    local = run(args.local, data, '--profiles')[0]
    for binary in args.replay:
        if run(binary, data, '--profiles')[0] != local:
            raise ValueError(('different grid replay', binary))
    if len(original) != len(rows):
        raise ValueError('missing native profiles')
    it = iter(local.splitlines())
    stride = 129*9*3
    count = exact = 0
    peak = 0.
    worst = None
    for (i, row), line in zip(rows, original):
        key, *fields = line.split()
        if int(key) != i or len(fields) != int(row.split()[6])*(stride+5):
            raise ValueError(('profile dimensions', key))
        for start in range(0, len(fields), stride+5):
            values = list(map(float, fields[start+5:start+5+stride]))
            samples = list(map(float, next(it).split()))
            if len(samples) != stride or not all(map(isfinite, samples+values)):
                raise ValueError(('bad grid', i))
            for j in range(0, stride, 3):
                a, b = values[j:j+3], samples[j:j+3]
                delta = dist(a, b)
                if delta > peak:
                    peak, worst = delta, i
                exact += struct.pack('3d', *a) == struct.pack('3d', *b)
                count += 1
    if next(it, None) is not None or peak > 1.e-8:
        raise ValueError(('grid mismatch', worst, peak))
    return dict(points=count, identical=exact, max_distance=peak, worst_case=worst)


def trim_stress(args):
    """Replay the independent sweep and send its retained largest wall gap to SMLib."""
    replay = []
    for binary in [args.local, *args.replay]:
        gaps, totals = run(binary, '', '--trim-stress')[0].splitlines()
        label, wall, cap = gaps.split()
        count, spans, elapsed = map(int, totals.split())
        if label != 'gaps' or count != 100000 or spans != 9815303 or elapsed <= 0:
            raise ValueError(('incomplete trim sweep', binary))
        replay.append((float(wall), float(cap)))
    if any(pair != replay[0] for pair in replay):
        raise ValueError('different stress peaks')
    row = ('6 2.9796045918593981 2.9796045918593981 13.67802803389873 '
           '0.71931839070431813 0 1 0 2.9796045918593981 0 0.71931839070431813')
    sample = trims([(90946, row)], args)
    if sample['wall']['max_gap'] != replay[0][0]:
        raise ValueError('recheck worst stress case')
    return dict(seed=739031, count=count, spans=spans, replays=len(args.replay),
                max_wall_gap=replay[0][0], max_cap_gap=replay[0][1],
                reference_case=90946, reference_input=row, comparison=sample)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('local', 'observer', 'original', 'output'):
        parser.add_argument(name, type=Path)
    parser.add_argument('--replay', type=Path, action='append', default=[])
    parser.add_argument('--stress', action='store_true', help='include the 100000-trace trim sweep')
    parser.add_argument('--count', type=int, default=1024)
    parser.add_argument('--jobs', type=int, default=4)
    args = parser.parse_args()
    if args.jobs < 1 or args.count < 1:
        parser.error('positive jobs and count required')
    mixed = [(i, row) for i, (name, row, *_) in enumerate(operations.cases(1000), 1) if name == 'rim']
    extra = [(i, row) for i, (_, row, _) in enumerate(blends.cases(args.count, 'rim'), 1)]
    report = dict(seed=blends.SEED, mixed=compare(mixed, args, True), extra=compare(extra, args, False))
    if args.stress:
        report['stress'] = trim_stress(args)
    args.output.write_text(json.dumps(report, indent=2, sort_keys=True)+'\n')
    print(report)
