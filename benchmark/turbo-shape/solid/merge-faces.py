"""Replay explicit roof divisions on the same closed input in SMLib and HeldBody."""

import argparse
from collections import Counter, defaultdict
import hashlib
from itertools import islice
import json
import math
from pathlib import Path
import random
import runpy
import statistics
import subprocess

from sewing import decode, number, volume


geometry = runpy.run_path(str(Path(__file__).with_name('seam-geometry.py')))


def samples():
    """Keep the original 1,024 probes, then vary all the masks independently."""
    for seed in (900734, 728351, 389282, 37152):
        rng = random.Random(seed)
        for name in ('binary', 'fractional', 'gap', 'turned', 'mixed'):
            for i in range(256):
                n = rng.choice([2, 4, 8, 16]) if name == 'binary' else rng.randint(2, 20)
                all_edges = (1 << (n - 1)) - 1
                mask = all_edges if i % 3 == 0 else rng.randint(1, all_edges)
                size = tuple(rng.randint(32, 2200) / 128. for _ in range(3))
                gap = rng.uniform(1.e-7, .00039) if name in ('gap', 'mixed') else 0.
                flip = rng.getrandbits(25) if name in ('turned', 'mixed') else 0
                yield name, (*size, n, gap, 0, flip, mask)


def measure(native, reference, selected, output):
    """Time only rows that passed both strict binary comparisons."""
    times = defaultdict(list)
    for start in range(0, len(selected), 64):
        batch = selected[start:start + 64]
        raw = b''.join(line for _, line, _ in batch)
        for i in range(5):
            order = (('native', native), ('smlib', reference))
            for key, exe in (order if i % 2 == 0 else reversed(order)):
                results = subprocess.check_output([exe, '--merge'], input=raw, timeout=180)
                for (name, _, expected), result in zip(batch, results.splitlines(), strict=True):
                    ns, data = result.split(b' ', 1)
                    if hashlib.sha256(data).digest() != expected:
                        raise ValueError(('nondeterministic merge', name))
                    times[key].append(int(ns))
    report = dict(rows=len(selected), rounds=5, groups=Counter(x[0] for x in selected))
    for key, values in times.items():
        report[key] = dict(median_ns=statistics.median(values), p95_ns=sorted(values)[int(.95 * len(values))])
    output.write_text(json.dumps(report, indent=2, sort_keys=True) + '\n')


def compare(native, reference, output, timings):
    groups = defaultdict(Counter)
    digests = defaultdict(hashlib.sha256)
    examples = {}
    peaks = defaultdict(float)
    rows = samples()
    selected = []
    while batch := list(islice(rows, 128)):
        inputs = [(' '.join(map(str, row)) + '\n').encode() for _, row in batch]
        raw = b''.join(inputs)
        digests['inputs'].update(raw)
        streams = []
        for key, exe in (('native', native), ('smlib', reference)):
            for args in (['--merge'], ['--geometry', '--merge']):
                results = subprocess.check_output([exe, *args], input=raw, timeout=180).splitlines()
                if len(args) == 1:
                    results = [record.split(b' ', 1)[1] for record in results]
                digest = digests[key + ('_rings' if len(args) == 1 else '_geometry')]
                for record in results:
                    digest.update(record + b'\n')
                streams.append(results)
        for (name, row), line, left, a, right, b in zip(batch, inputs, *streams, strict=True):
            group = groups[name]
            group['count'] += 1
            x, y = (list(map(int, record.split())) for record in (left, right))
            local, original = decode(x), decode(y)
            sx, sy, sz, strips, gap, tol, flip, mask = row
            if x[:6] != y[:6]:
                raise ValueError(('merge status or incidence', row, x[:6], y[:6]))
            remaining = strips - mask.bit_count()
            geometry['check_solid']((sx, sy, sz, remaining, gap, tol, flip), x[:6], local)
            walls = [k for k in range(1, strips) if not mask & (1 << (k - 1))]
            axes = sorted({round(number(p[0]) * strips / sx) for loop in local for p in loop})
            if axes != [0, *walls, strips]:
                raise ValueError(('incorrect retained divisions', row, axes))
            if left == right:
                group['directed'] += 1
            elif volume(original) < 0. and local == sorted((p[0], *reversed(p[1:])) for p in original):
                group['opposite'] += 1
                examples.setdefault('opposite', row)
            else:
                raise ValueError(('changed ring', row))
            ok, closed, first = geometry['decode'](a)
            status, solid, second = geometry['decode'](b)
            if (ok, closed, status, solid) != (1, 1, 1, 1):
                raise ValueError(('invalid geometry', row))
            if a == b:
                group['geometry'] += 1
                if left == right:
                    group['both'] += 1
                    selected.append((name, line, hashlib.sha256(left).digest()))
            for field, table in first.items():
                other = second[field]
                if len(table) != x[{'vertices': 2, 'edges': 3, 'supports': 5}[field]]:
                    raise ValueError(('wrong sample count', field, row))
                if table == other:
                    group[field] += 1
                    continue
                if field == 'supports':
                    # Separate base, walls and lid by level, then match roof strips by X.
                    table = sorted(table, key=lambda p: p[::-1])
                    other = sorted(other, key=lambda p: p[::-1])
                for p, q in zip(table, other, strict=True):
                    if p == q:
                        continue
                    if ((field == 'edges' and p[:6] != q[:6]) or
                            (field == 'vertices' and p[:3] != q[:3])):
                        raise ValueError(('changed topology', field, row))
                    for j, (c, d) in enumerate(zip(p, q, strict=True)):
                        if c == d:
                            continue
                        key = field + ('_radius' if field != 'supports' and j == len(p)-1 else '')
                        delta = abs(number(c) - number(d))
                        if not math.isfinite(delta):
                            raise ValueError(('invalid field', row, key))
                        if key not in examples or delta > peaks[key]:
                            examples[key] = dict(row=row, component=j, native=p, smlib=q)
                        peaks[key] = max(peaks[key], delta)
    report = dict(groups=groups, peaks=peaks, examples=examples,
                  hashes={key: digest.hexdigest() for key, digest in digests.items()})
    output.write_text(json.dumps(report, sort_keys=True, indent=2) + '\n')
    print(dict(groups), dict(peaks), hashlib.sha256(output.read_bytes()).hexdigest(), flush=True)
    if len(groups) != 5 or any(g['count'] != 1024 for g in groups.values()) or groups['binary']['both'] != 1024:
        raise ValueError('unexpected merge population or binary-roof failure')
    if (sum(g['vertices'] for g in groups.values()) != 5120 or
            any(g['directed'] + g['opposite'] != g['count'] for g in groups.values()) or
            set(peaks) - {'edges', 'supports'}):
        raise ValueError('changed vertex, radius or ring result')
    if timings:
        measure(native, reference, selected, timings)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('native', type=Path)
    parser.add_argument('reference', type=Path)
    parser.add_argument('output', type=Path)
    parser.add_argument('--timings', type=Path)
    compare(**vars(parser.parse_args()))
