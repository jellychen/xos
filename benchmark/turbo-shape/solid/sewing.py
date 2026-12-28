"""Compare directed planar seams, preserving differences from the pinned SMLib build."""

import argparse
from collections import Counter, defaultdict
import hashlib
import json
from pathlib import Path
import statistics
import struct
import subprocess


def cases():
    """Use dyadic dimensions for exact seams, then probe both tolerance passes."""
    for i in range(32):
        dims = (1. + i / 8., 2. + (7 * i % 31) / 4., 1. + (11 * i % 29) / 8.)
        for strips in (1, 2, 4, 8):
            for mask in (0, 1, 5, 21, 42, 63, 85, 127, 255, 1023, 4095, 8191):
                yield 'coincident', (*dims, strips, 0, 0, mask)
        for strips in (3, 5, 7):
            yield 'fractional', (*dims, strips, 0, 0, 0)
        yield 'missing', (*dims, 0, 0, 0, 0)
        for gap in (-.00041, -.0002, -.00007, -1e-8, -1e-12, 1e-12, 1e-8, .00007, .0002, .00041):
            for tol in (0, 1.e-6, 1.e-5):
                for strips in (1, 2):
                    yield 'gap', (*dims, strips, gap, tol, 0)


def decode(values):
    """Keep winding unchanged and verify that all encoded face data was consumed."""
    stream = iter(values[6:])
    loops = []
    for _ in range(values[5]):
        n = next(stream)
        if n < 3:
            raise ValueError('short ring')
        loops.append(tuple(tuple(next(stream) for _ in range(3)) for _ in range(n)))
    if next(stream, None) is not None:
        raise ValueError('trailing data')
    return loops


def number(word):
    return struct.unpack('>d', struct.pack('>Q', word))[0]


def volume(loops):
    """Independent signed volume by triangulated planar rings, including collinear splits."""
    total = 0.
    for loop in loops:
        points = [tuple(map(number, p)) for p in loop]
        x, y, z = points[0]
        for (u, v, w), (a, b, c) in zip(points[1:], points[2:]):
            total += x * (v*c - w*b) + y * (w*a - u*c) + z * (u*b - v*a)
    return total / 6.


def cycle_error(local, original):
    """Pair each oriented loop with a unique same-length loop up to cyclic rotation."""
    unused = list(original)
    worst = 0.
    for loop in local:
        def distance(other):
            return min(max(abs(number(x) - number(y))
                           for a, b in zip(loop, other[i:] + other[:i])
                           for x, y in zip(a, b)) for i in range(len(loop)))
        matches = [(distance(other), j) for j, other in enumerate(unused)
                   if len(other) == len(loop)]
        if not matches:
            raise ValueError('unmatched seam')
        error, index = min(matches)
        worst = max(worst, error)
        unused.pop(index)
    if unused:
        raise ValueError('unmatched reference seam')
    return worst


def compare(native, reference, output, timings, rounds):
    rows = list(cases())
    raw = ''.join(' '.join(map(str, row)) + '\n' for _, row in rows).encode()
    if rounds < 1:
        raise ValueError('rounds must be positive')
    runs = {}
    times = {}
    for i in range(rounds):
        executables = (native, reference) if i % 2 == 0 else (reference, native)
        for exe in executables:
            lines = subprocess.check_output([exe], input=raw, timeout=300).splitlines()
            if exe not in runs:
                runs[exe] = lines
                times[exe] = [[] for _ in lines]
            for samples, first, line in zip(times[exe], runs[exe], lines, strict=True):
                ns, data = line.split(b' ', 1)
                if first.split(b' ', 1)[1] != data:
                    raise ValueError(('nondeterministic seam', exe))
                samples.append(int(ns))
    groups = defaultdict(Counter)
    examples = {}
    peak = 0.
    clocks = defaultdict(list)
    hashes = [hashlib.sha256(), hashlib.sha256()]
    for index, ((name, row), left, right) in enumerate(zip(rows, runs[native], runs[reference], strict=True)):
        seen = groups[name]
        seen['count'] += 1
        for digest, record in zip(hashes, (left, right)):
            digest.update(record.split(b' ', 1)[1] + b'\n')
        _, *x = map(int, left.split())
        _, *y = map(int, right.split())
        local, original = decode(x), decode(y)
        sx, sy, sz, strips, gap, tol, mask = row
        if x[0]:
            if not x[1] or x[4] or x[2] - x[3] + x[5] != 2 or volume(local) <= 0.:
                raise ValueError(('invalid output', row, x[:6]))
            if not gap and (x[2:6] != [6 + 2*strips, 9 + 3*strips, 0, 5 + strips]
                            or abs(volume(local) - sx*sy*sz) > 1.e-12 * sx*sy*sz):
                raise ValueError(('wrong solid', row, x[:6]))
        if (name in ('coincident', 'fractional') and not x[0]) or (not strips and x[0]):
            raise ValueError(('unexpected closure', row, x[:6]))
        if x == y:
            outcome = 'bit_equal'
            if name in ('coincident', 'gap') and x[1]:
                prefix = 'gap_' if name == 'gap' else ''
                clocks[prefix + 'native'].extend(times[native][index])
                clocks[prefix + 'smlib'].extend(times[reference][index])
        elif not x[0]:
            outcome = 'refused_closed' if y[1] else 'refused_open'
        elif not y[1]:
            outcome = 'native_only_closed'
        elif volume(original) < 0.:
            reversed_rings = sorted((loop[0], *reversed(loop[1:])) for loop in original)
            outcome = 'opposite' if x[:6] == y[:6] and local == reversed_rings else 'other'
        elif x[:6] == y[:6] and name == 'fractional':
            error = cycle_error(local, original)
            peak = max(peak, error)
            outcome = 'rounding' if error <= 1.e-14 else 'other'
        else:
            outcome = 'other'
        if outcome != 'bit_equal':
            examples.setdefault(name + '_' + outcome, dict(input=row, native=x, smlib=y))
        seen[outcome] += 1
    result = dict(rows=len(rows), inputs=hashlib.sha256(raw).hexdigest(),
                  native=hashes[0].hexdigest(), smlib=hashes[1].hexdigest(),
                  groups=groups, examples=examples, fractional_peak=peak)
    output.write_text(json.dumps(result, sort_keys=True, indent=2) + '\n')
    print(dict(groups), hashlib.sha256(output.read_bytes()).hexdigest())
    if any(g['other'] or g['native_only_closed'] for g in groups.values()):
        raise ValueError('unexpected topology, orientation or geometric mismatch')
    if (groups['fractional']['bit_equal'] != 96 or groups['gap']['bit_equal'] != 960 or
            groups['gap']['refused_open'] != 960 or groups['missing']['refused_open'] != 32):
        raise ValueError('directed split or seam closure changed')
    if timings:
        stats = {key: dict(count=len(v), median_ns=statistics.median(v),
                           p95_ns=sorted(v)[int(.95*len(v))]) for key, v in clocks.items()}
        timings.write_text(json.dumps(stats, indent=2) + '\n')
        print(stats)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('native', type=Path)
    parser.add_argument('reference', type=Path)
    parser.add_argument('output', type=Path)
    parser.add_argument('--timings', type=Path)
    parser.add_argument('--rounds', type=int, default=1)
    compare(**vars(parser.parse_args()))
