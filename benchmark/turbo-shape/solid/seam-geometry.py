"""Compare retained analytic geometry as well as welded topology for independent seams."""

import argparse
from collections import Counter, defaultdict
import hashlib
from itertools import islice
import json
from pathlib import Path
import random
import statistics
import subprocess

from sewing import cases, decode as rings, number, volume


def decode(raw):
    """Decode vertex, spatial edge and support tables without modifying bit patterns."""
    stream = iter(map(int, raw.split()))
    ok, closed = next(stream), next(stream)
    tables = {}
    for field, width in (('vertices', 4), ('edges', 16), ('supports', 3)):
        tables[field] = [tuple(next(stream) for _ in range(width)) for _ in range(next(stream))]
    if next(stream, None) is not None:
        raise ValueError('extra output')
    return ok, closed, tables


def expanded():
    """Keep the initial probe set separate from the independently seeded larger replay."""
    yield from cases()
    for group, seed, count in (('probe', 727484, 4096), ('holdout', 319443, 10000)):
        rng = random.Random(seed)
        for _ in range(count):
            dims = [rng.randrange(32, 2048) / 128. for _ in range(3)]
            n = rng.choice([1, 2, 4, 8])
            yield group, (*dims, n, rng.uniform(1.e-7, .000399), 0, 0)

    for group in ('fractional_random', 'fractional_gap'):
        rng = random.Random(658619)
        for _ in range(1024):
            dims = [rng.randrange(32, 2048) / 128. for _ in range(3)]
            n = rng.choice([3, 5, 7, 9, 11, 13])
            gap = rng.uniform(1.e-7, .000399) if group == 'fractional_gap' else 0
            yield group, (*dims, n, gap, 0, 0)

    rng = random.Random(328523)
    for _ in range(2048):
        dims = [rng.randrange(32, 2048) / 128. for _ in range(3)]
        yield 'turned', (*dims, rng.randint(3, 19), rng.uniform(1.e-7, .000399),
                         0, rng.getrandbits(24))

    rng = random.Random(892362)
    for _ in range(8192):
        dims = [rng.randint(10, 3500) / 128. for _ in range(3)]
        yield 'turned_wide', (*dims, rng.randint(2, 25), rng.uniform(1.e-7, .00039),
                              0, rng.getrandbits(30))


def replay(native, reference, digests):
    """Bound peak memory independently of the number of randomized assemblies."""
    rows = expanded()
    while batch := list(islice(rows, 512)):
        raw = ''.join(' '.join(map(str, row)) + '\n' for _, row in batch).encode()
        digests['inputs'].update(raw)
        results = []
        for name, exe in (('native', native), ('smlib', reference)):
            data = subprocess.check_output([exe, '--geometry'], input=raw, timeout=300)
            digests[name].update(data)
            results.append(data.splitlines())
        yield from zip(batch, *results, strict=True)


def check_solid(row, header, loops):
    """Check winding, incidence and a single circular fan per vertex independently of Body."""
    sx, sy, sz, n, gap, _, _ = row
    signed = volume(loops)
    if header != [1, 1, 6 + 2*n, 9 + 3*n, 0, 5 + n] or not signed > 0.:
        raise ValueError(('invalid closed assembly', row, header))
    # Welded roof vertices may lie on either side of the gap. This independent
    # envelope does not relax the bit comparisons below.
    low, high = sorted((sx * sy * sz, sx * sy * (sz + gap)))
    if not low * (1. - 1.e-12) <= signed <= high * (1. + 1.e-12):
        raise ValueError(('volume outside weld envelope', row, signed, low, high))
    fans = defaultdict(dict)
    for loop in loops:
        if len(set(loop)) != len(loop):
            raise ValueError(('repeated corner', row))
        for i, vertex in enumerate(loop):
            previous, following = loop[i - 1], loop[(i + 1) % len(loop)]
            if previous in fans[vertex]:
                raise ValueError(('duplicate directed edge', row))
            fans[vertex][previous] = following
    if len(fans) != header[2] or sum(map(len, fans.values())) != 2 * header[3]:
        raise ValueError(('incorrect vertex or edge count', row))
    pending = [next(iter(fans))]
    reached = set(pending)
    while pending:
        for neighbor in fans[pending.pop()]:
            if neighbor not in reached:
                reached.add(neighbor)
                pending.append(neighbor)
    if len(reached) != len(fans):
        raise ValueError(('disconnected shell', row))
    for fan in fans.values():
        start = current = next(iter(fan))
        while current in fan:
            current = fan.pop(current)
        if fan or current != start:
            raise ValueError(('open or disconnected vertex fan', row))


def directed(native, reference, rows, equal):
    """Compare complete oriented rings on the same inputs as the geometry stream."""
    digests = [hashlib.sha256(), hashlib.sha256()]
    counts = defaultdict(Counter)
    for start in range(0, len(rows), 256):
        batch = rows[start:start + 256]
        raw = ''.join(' '.join(map(str, row)) + '\n' for _, row in batch).encode()
        streams = [subprocess.check_output([exe], input=raw, timeout=300).splitlines()
                   for exe in (native, reference)]
        for (name, row), left, right in zip(batch, *streams, strict=True):
            for digest, record in zip(digests, (left, right)):
                digest.update(record.split(b' ', 1)[1] + b'\n')
            x, y = (list(map(int, line.split()[1:])) for line in (left, right))
            local, original = rings(x), rings(y)
            stats = counts[name]
            stats['count'] += 1
            if x[:2] == [0, 0] and y[:2] == [1, 0] and not local:
                stats['refused_open'] += 1
                continue
            check_solid(row, x[:6], local)
            if x == y:
                stats['bit_equal'] += 1
                if row in equal:
                    stats['geometry_and_rings'] += 1
            elif (x[:6] == y[:6] and volume(original) < 0. and
                  local == sorted((loop[0], *reversed(loop[1:])) for loop in original)):
                stats['opposite'] += 1
            else:
                raise ValueError(('unexpected ring difference', row))
    if sum(g['count'] for g in counts.values()) != 29968:
        raise ValueError(('unexpected replay size', counts))
    for name, stats in counts.items():
        if (stats['bit_equal'] != stats['geometry_and_rings'] or
                stats['count'] != stats['bit_equal'] + stats['refused_open'] + stats['opposite']):
            raise ValueError(('inconsistent geometry and winding', name, stats))
    return dict(groups=counts, native=digests[0].hexdigest(), smlib=digests[1].hexdigest())


def compare(native, reference, output):
    digests = {name: hashlib.sha256() for name in ('inputs', 'native', 'smlib')}
    counts = defaultdict(Counter)
    examples = {}
    equal = set()
    peaks = {'edges': 0., 'supports': 0.}
    for (name, row), left, right in replay(native, reference, digests):
        x, y = decode(left), decode(right)
        stats = counts[name]
        stats['count'] += 1
        if x == y:
            equal.add(row)
        if x[0] != x[1] or (y[1] and not y[0]):
            raise ValueError(('inconsistent status', row))
        if not y[1]:
            if x[0] or x[1]:
                raise ValueError(('published open reference', row))
            stats['refused_open'] += 1
            continue
        if not x[0] or not x[1]:
            examples.setdefault('rejected', row)
            stats['refused_closed'] += 1
            continue
        if x == y:
            stats['bit_equal'] += 1
        for field, items in x[2].items():
            other = y[2][field]
            if name in ('turned', 'turned_wide') and field in ('vertices', 'edges'):
                key = 'positions' if field == 'vertices' else 'spatial_samples'
                if [p[:-1] for p in items] == [p[:-1] for p in other]:
                    stats[key] += 1
            if items == other:
                stats[field] += 1
            else:
                if len(items) != len(other):
                    raise ValueError(('count mismatch', field, row))
                if name == 'fractional':
                    if field == 'vertices':
                        raise ValueError(('welded vertex or zone changed', row))
                    if field == 'supports':
                        # Sort by level and side before comparing strip centers along X.
                        items = sorted(items, key=lambda p: p[::-1])
                        other = sorted(other, key=lambda p: p[::-1])
                    for a, b in zip(items, other, strict=True):
                        if field == 'edges' and (a[:6] != b[:6] or a[-1] != b[-1]):
                            raise ValueError(('edge endpoints or zone changed', row))
                        error = max(abs(number(i) - number(j)) for i, j in zip(a, b, strict=True))
                        peaks[field] = max(peaks[field], error)
                a, b = next((a, b) for a, b in zip(items, other) if a != b)
                examples.setdefault(name + '_' + field, dict(row=row, native=list(map(number, a)),
                                                              smlib=list(map(number, b))))
    report = dict(groups=counts, examples=examples, fractional_peak=peaks)
    report['directed'] = directed(native, reference, list(expanded()), equal)
    report.update({name: digest.hexdigest() for name, digest in digests.items()})
    output.write_text(json.dumps(report, sort_keys=True, indent=2) + '\n')
    print(dict(counts), hashlib.sha256(output.read_bytes()).hexdigest())
    if counts['fractional']['vertices'] != 96 or counts['missing']['refused_open'] != 32:
        raise ValueError('fractional assembly or missing roof status changed')
    for name, count in (('turned', 2048), ('turned_wide', 8192)):
        turned = counts[name]
        if (turned['count'] != count or turned['bit_equal'] != count or
                report['directed']['groups'][name]['count'] != count):
            raise ValueError(('flipped fractional assembly regressed', name, turned))
    for name in ('gap', 'coincident', 'probe', 'holdout', 'fractional',
                 'fractional_random', 'fractional_gap'):
        allowed = 960 if name == 'gap' else 0
        if (counts[name]['refused_open'] != allowed or
                counts[name]['bit_equal'] != counts[name]['count'] - allowed):
            raise ValueError(('retained seam geometry differs', name))


def time_turned(native, reference, output):
    """Time a fixed spread of both flipped groups after verifying each measured result."""
    groups = {'turned': 4, 'turned_wide': 16}
    report = {}
    for name, stride in groups.items():
        rows = [row for group, row in expanded() if group == name][::stride]
        if len(rows) != 512:
            raise ValueError(('changed timing population', name))
        times = defaultdict(list)
        inputs = hashlib.sha256()
        for offset in range(0, len(rows), 64):
            batch = rows[offset:offset + 64]
            raw = ''.join(' '.join(map(str, row)) + '\n' for row in batch).encode()
            geometry = [subprocess.check_output([exe, '--geometry'], input=raw, timeout=300)
                        for exe in (native, reference)]
            if geometry[0] != geometry[1] or len(geometry[0].splitlines()) != len(batch):
                raise ValueError(('changed timing geometry', name, offset))
            eligible = []
            for i in range(5):
                order = (('native', native), ('smlib', reference))
                if i % 2:
                    order = order[::-1]
                runs = {key: subprocess.check_output([exe], input=raw, timeout=300).splitlines()
                        for key, exe in order}
                for j, (row, left, right) in enumerate(zip(batch, runs['native'], runs['smlib'], strict=True)):
                    a, x = left.split(b' ', 1)
                    b, y = right.split(b' ', 1)
                    if not i:
                        record = list(map(int, x.split()))
                        local = rings(record)
                        check_solid(row, record[:6], local)
                        if x != y:
                            other = list(map(int, y.split()))
                            original = rings(other)
                            if (other[:6] != record[:6] or not volume(original) < 0. or
                                    local != sorted((p[0], *reversed(p[1:])) for p in original)):
                                raise ValueError(('unexpected timing mismatch', row))
                        else:
                            inputs.update((' '.join(map(str, row)) + '\n').encode())
                        eligible.append((x, y))
                    if (x, y) != eligible[j]:
                        raise ValueError(('nondeterministic timing result', row))
                    if x == y:
                        times['native'].append(int(a))
                        times['smlib'].append(int(b))
        count = len(times['native']) // 5
        if not count:
            raise ValueError(('no matching results', name))
        stats = {key: dict(median_ns=statistics.median(v), p95_ns=sorted(v)[int(.95 * len(v))])
                 for key, v in times.items()}
        report[name] = dict(samples=len(rows), matched=count, inputs=inputs.hexdigest(), rounds=5, **stats)
    output.write_text(json.dumps(report, indent=2) + '\n')
    print(report)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('native', type=Path)
    parser.add_argument('reference', type=Path)
    parser.add_argument('output', type=Path)
    parser.add_argument('--time-turned', action='store_true', help='write timings for the flipped subsets only')
    args = parser.parse_args()
    run = time_turned if args.time_turned else compare
    run(args.native, args.reference, args.output)
