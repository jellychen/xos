"""Verify oriented SMLib edge strings and retained SolidCore chain membership."""

from collections import Counter
from concurrent.futures import ThreadPoolExecutor
from hashlib import sha256
from math import isfinite
from pathlib import Path
import argparse
import json
import random
import subprocess

import blends


def decode(line, mode):
    it = iter(line.split())
    index, size = int(next(it)), int(next(it))
    if not size:
        raise ValueError(('empty output', index))
    geometry = [tuple(float(next(it)) for _ in range(6)) for _ in range(size)]
    strings, walks = [], []
    for seed in range(size):
        if mode != 'solidcore':
            path = [int(next(it)) for _ in range(int(next(it)))]
            if (seed+1 not in path or len(set(map(abs, path))) != len(path)
                    or not all(1 <= abs(e) <= size for e in path)):
                raise ValueError(('bad oriented path', index, seed, path))
            strings.append(path)
        if mode != 'smlib':
            members = [int(next(it)) for _ in range(int(next(it)))]
            if (not members or members[0] != seed or len(set(members)) != len(members)
                    or not all(0 <= e < size for e in members)):
                raise ValueError(('bad chain', index, seed, members))
            walks.append(members)
    if next(it, None) is not None:
        raise ValueError('trailing fields')
    return index, geometry, strings, walks


def alignment(local, external):
    """Use both spatial endpoints to recover native edge ids and curve orientation."""
    if len(local) != len(external):
        raise ValueError('different edge counts')
    table = {}
    peak = 0.
    for j, q in enumerate(external, 1):
        choices = []
        for i, p in enumerate(local, 1):
            for key, end in ((i, p), (-i, p[3:]+p[:3])):
                distance = max(abs(x-y) for x, y in zip(end, q))
                if isfinite(distance) and distance <= 1.e-7:
                    choices.append((distance, key))
        if len(choices) != 1:
            raise ValueError(('missing or ambiguous edge', j, choices))
        distance, key = choices[0]
        table[j] = key
        table[-j] = -key
        peak = max(peak, distance)
    if len(set(table.values())) != 2*len(local):
        raise ValueError('non-bijective match')
    return table, peak


def canonical(path, seed, edges):
    """Closed contours may have a different first use. Anchor at the positive seed."""
    if -seed in path:
        path = [-i for i in reversed(path)]
    def segment(i):
        p = edges[abs(i)-1]
        return (p[:3], p[3:]) if i > 0 else (p[3:], p[:3])
    if any(segment(a)[1] != segment(b)[0] for a, b in zip(path, path[1:])):
        raise ValueError(('disconnected string', path))
    if segment(path[0])[0] == segment(path[-1])[1]:
        pos = path.index(seed)
        path = path[pos:]+path[:pos]
    return path


def compare(local, reference, mode, counts):
    i, edges, paths, members = decode(local, 'local')
    j, source, strings, walks = decode(reference, mode)
    if i != j:
        raise ValueError('row mismatch')
    table, error = alignment(edges, source)
    counts['max_endpoint_error'] = max(counts['max_endpoint_error'], error)
    for k in range(len(edges)):
        seed = abs(table[k+1])
        counts['queries'] += 1
        if mode == 'smlib':
            a = canonical(paths[seed-1], seed, edges)
            b = canonical([table[e] for e in strings[k]], seed, edges)
            if a != b:
                raise ValueError((mode, i, seed, a, b))
            counts['oriented_uses'] += len(a)
        else:
            a = members[seed-1]
            b = [abs(table[e+1])-1 for e in walks[k]]
            if set(a) != set(b):
                raise ValueError((mode, i, seed, a, b))
            counts['same_order'] += a == b
        counts['expanded'] += len(a) > 1
        counts['longest'] = max(counts['longest'], len(a))


def fixtures(count):
    """Cut one through four parallel edges with unequal radii on all three axes."""
    rng = random.Random(916438)
    for i, (_, row, _) in enumerate(blends.cases(count, 'each'), 1):
        data = row.split()
        n = (i-1) % 4 + 1
        picks = [data[j:j+4] for j in range(7, len(data), 4)]
        rng.shuffle(picks)
        yield ' '.join([str(i), *data[:6], str(n), *(x for p in picks[:n] for x in p)])


def trial(binary, data):
    result = subprocess.run([binary, '--chains'], input=data, text=True, capture_output=True,
                            timeout=240, check=True)
    lines = result.stdout.splitlines()
    if len(lines) != data.count('\n'):
        raise ValueError((binary, len(lines)))
    return lines


def audit(args):
    data = ''.join(row+'\n' for row in fixtures(args.count))
    local = trial(args.local, data)
    for binary in args.replay:
        if trial(binary, data) != local:
            raise ValueError(('unstable replay', binary))
    report = dict(fixtures=args.count, input_sha256=sha256(data.encode()).hexdigest(),
                  seed=blends.SEED, shuffle_seed=916438, degrees=.5, replays=len(args.replay))
    with ThreadPoolExecutor(max_workers=2) as pool:
        checks = {name: pool.submit(trial, getattr(args, name), data)
                  for name in ('smlib', 'solidcore')}
        for name, check in checks.items():
            counts = Counter()
            for cpp, other in zip(local, check.result()):
                compare(cpp, other, name, counts)
            report[name] = counts
    return report


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ('local', 'smlib', 'solidcore', 'output'):
        parser.add_argument(key, type=Path)
    parser.add_argument('--count', type=int, default=1024)
    parser.add_argument('--replay', type=Path, action='append', default=[])
    options = parser.parse_args()
    if options.count < 4:
        parser.error('at least four fixtures required')
    result = audit(options)
    options.output.write_text(json.dumps(result, indent=2, sort_keys=True)+'\n')
    print(result)
