"""Replay all valid box face sets with the SMLib and held-sheet drivers."""

import argparse
import csv
import hashlib
import json
from pathlib import Path
import random
import statistics
import subprocess


OPERATIONS = ('copy', 'remove', 'reverse', 'unstitch', 'stitch')


def fixtures(seed, boxes):
    rng = random.Random(seed)
    for i in range(boxes):
        scale = (.125, 1., 10., 128.)[i % 4]
        size = [rng.uniform(.5, 4.) * scale for _ in range(3)]
        origin = [-rng.uniform(.1, .9) * s for s in size] if i % 4 else [0., 0., 0.]
        for op in range(len(OPERATIONS)):
            for mask in range(1, 63 if op == 1 else 64):
                yield [*size, *origin, mask, op]


def replay(exe, raw):
    return subprocess.check_output([exe], input=raw, timeout=240).splitlines()


def compare(native, reference, output, timings, boxes, seed):
    digest = hashlib.sha256()
    checks = {name: dict(count=0, topology=0, rims=0, loops=0, equal=0) for name in OPERATIONS}
    samples = {name: {'native': [], 'smlib': []} for name in OPERATIONS}
    evidence = {key: hashlib.sha256() for key in ('native', 'smlib')}
    inputs = list(fixtures(seed, boxes))
    for start in range(0, len(inputs), 314):
        rows = inputs[start:start+314]
        raw = ''.join(' '.join(map(str, row)) + '\n' for row in rows).encode()
        digest.update(raw)
        programs = [('native', native), ('smlib', reference)]
        if (start // 314) % 2:
            programs.reverse()
        results = {key: replay(exe, raw) for key, exe in programs}
        for row, left, right in zip(rows, results['native'], results['smlib'], strict=True):
            op = OPERATIONS[row[-1]]
            stats = checks[op]
            stats['count'] += 1
            records = []
            for name, line in [('native', left), ('smlib', right)]:
                ns, record = line.split(b' ', 1)
                items = record.split()
                if len(items) != 5 + 6*int(items[2]) + 12*int(items[3]) or int(items[3]) == 0:
                    raise ValueError((name, row, 'invalid fields'))
                evidence[name].update(record + b'\n')
                samples[op][name].append(int(ns))
                edge_end = 5 + 6*int(items[2])
                records.append((items[:5], items[5:edge_end], items[edge_end:]))
            x, y = records
            for i, key in enumerate(('topology', 'rims', 'loops')):
                stats[key] += int(x[i] == y[i])
            stats['equal'] += int(x == y)
            if x != y and 'first_difference' not in stats:
                stats['first_difference'] = dict(inputs=row, native=left.split(b' ', 1)[1].decode(),
                                                  smlib=right.split(b' ', 1)[1].decode())
    report = dict(seed=seed, boxes=boxes, rows=len(inputs), input_sha256=digest.hexdigest(),
                  results={key: value.hexdigest() for key, value in evidence.items()}, groups=checks)
    output.write_text(json.dumps(report, sort_keys=True, indent=2) + '\n')
    print(output, hashlib.sha256(output.read_bytes()).hexdigest())
    if any(row['count'] != row['equal'] for row in checks.values()):
        raise ValueError('sheet comparison differs, see first_difference')
    if timings:
        summary = {op: {key: dict(median_ns=statistics.median(times),
                                  p95_ns=sorted(times)[int(.95*len(times))], count=len(times))
                        for key, times in group.items()} for op, group in samples.items()}
        timings.write_text(json.dumps(summary, sort_keys=True, indent=2) + '\n')


def compare_fans(native, reference, path):
    """Preserve all original fan degrees, including every pinched reference selection."""
    rows = []
    for left, right in zip(replay(native, b''), replay(reference, b''), strict=True):
        x, y = [list(map(int, row.split())) for row in (left, right)]
        if x[:2] != y[:2] or len(y) != 14 or y[2] != 1 or y[3] != y[1]:
            raise ValueError(('reference fan', x, y))
        if max(y[8:]) == 4:
            if x[2:] != [0]:
                raise ValueError(('published pinch', x, y))
        elif x != y or any(degree not in (0, 2) for degree in y[8:]):
            raise ValueError(('regular fan', x, y))
        rows.append([OPERATIONS[y[0]], y[1], x[2], *y[2:]])
    if len(rows) != 509 or sum(row[2] for row in rows) != 269:
        raise ValueError('changed octahedron coverage')
    with path.open('w', newline='') as out:
        writer = csv.writer(out, lineterminator='\n')
        writer.writerow(['operation', 'mask', 'native_accepted', 'smlib_accepted',
                         'smlib_mask', 'faces', 'vertices', 'edges', 'free_edges',
                         'positive_x', 'positive_y', 'negative_x', 'negative_y', 'north', 'south'])
        writer.writerows(rows)
    print(path, hashlib.sha256(path.read_bytes()).hexdigest())


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('native', type=Path)
    parser.add_argument('reference', type=Path)
    parser.add_argument('output', type=Path)
    parser.add_argument('--timings', type=Path)
    parser.add_argument('--boxes', type=int, default=64)
    parser.add_argument('--seed', type=int, default=537482)
    parser.add_argument('--fans', type=Path, nargs=3, metavar=('NATIVE', 'SMLIB', 'CSV'))
    options = vars(parser.parse_args())
    fans = options.pop('fans')
    compare(**options)
    if fans:
        compare_fans(*fans)
