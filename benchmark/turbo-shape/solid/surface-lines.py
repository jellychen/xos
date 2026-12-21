"""Compare signed meetings to NVIDIA SMLib, SolidCore and analytic sections."""

import argparse
from collections import Counter
import json
import math
from pathlib import Path
import random
from statistics import median
import struct
import subprocess
import tempfile


def sample(rng, i):
    """Use z=2+8u(1-u)v(1-v), x=4u, y=3v. Return signed distance, XYZ and UV."""
    u, v = rng.uniform(.01, .99), rng.uniform(.01, .99)
    scale = (-1 if rng.randrange(2) else 1) * 10 ** rng.uniform(-1, 1)
    sign = math.copysign(1, scale)
    height = 2 + 8*u*(1-u)*v*(1-v)
    case = i % 10
    if case in (0, 1, 2):
        name = ('vertical', 'boundary', 'outside')[case]
        if case == 1:
            u, height = float(rng.randrange(2)), 2.
        elif case == 2:
            u = -u
        z = rng.uniform(-3, 6)
        hits = [(sign*(height-z), 4*u, 3*v, height, u, v)]
        return name, (4*u, 3*v, z, 0, 0, scale), [] if case == 2 else hits
    a = rng.uniform(-1, 2)
    if case == 3:
        u = rng.uniform(.01, .48)
        z = 2 + 8*(u*(1-u))**2
        hits = [(5*sign*(t-a), 4*t, 3*t, z, t, t) for t in (u, 1-u)]
        return 'diagonal', (4*a, 3*a, z, 4*scale, 3*scale, 0), sorted(hits)
    if case == 4:
        return 'coincident', (4*a, 0, 2, scale, 0, 0), []
    if case == 5:
        v = .5
        return 'tangent', (4*a, 1.5, 2.5, scale, 0, 0), [(4*sign*(.5-a), 2, 1.5, 2.5, .5, .5)]
    k = 8*v*(1-v)
    if case == 6:
        z = 2 + k/4 + 1e-7
        # Tangency in U leaves a scalar closest-point equation in V.
        lo, hi = 0., 1.
        for _ in range(50):
            q = (lo+hi)/2
            if 9*(q-v) + (2*q*(1-q)+2-z)*(2-4*q) < 0:
                lo = q
            else:
                hi = q
        return 'above', (4*a, 3*v, z, scale, 0, 0), [(4*sign*(.5-a), 2., 3*v, z, .5, q)]
    if case == 7:
        u, w, name = rng.uniform(.02, .42), rng.uniform(.58, .98), 'inclined'
    elif case == 8:
        u, w, name = rng.uniform(.05, .85), rng.uniform(1.1, 1.9), 'one_side'
    else:
        u, w, name = .5-1e-4, .5+1e-4, 'close_pair'
    slope = k*(1-u-w)
    z = 2 + k*u*w + slope*a
    length = math.hypot(4, slope)
    hits = [(sign*length*(t-a), 4*t, 3*v, 2+k*t*(1-t), t, v)
            for t in (u, w) if t <= 1]
    # SMLib reports the pair as a range when the midpoint stays inside the tolerance.
    return name, (4*a, 3*v, z, 4*scale, 0, slope*scale), [] if case == 9 else sorted(hits)


def run(command, rows):
    data = ''.join(f"{i} " + ' '.join(map(str, row)) + '\n'
                   for i, (_, row, _) in enumerate(rows))
    out = subprocess.run(command, text=True, input=data, capture_output=True, check=True)
    lines = out.stdout.splitlines()
    if len(lines) != len(rows):
        raise ValueError((len(lines), len(rows)))
    for i, line in enumerate(lines):
        key, ns, count, *fields = line.split()
        size = int(count)
        if int(key) != i or size < -1 or len(fields) != 6*max(size, 0):
            raise ValueError(line)
        hits = [tuple(map(float, fields[6*j:6*j+6])) for j in range(size)]
        yield int(ns), hits if size >= 0 else None


def check(hits, exact):
    if hits is None:
        return 'incomplete', None
    if len(hits) != len(exact):
        return 'count', None
    error = max((abs(a-b) for hit, truth in zip(hits, exact)
                 for a, b in zip(hit, truth)), default=0.)
    if any(not math.isfinite(x) for h in hits for x in h):
        return 'nonfinite', None
    return ('ok' if error <= 1e-8 else 'position'), error


def report(rows, answers):
    status, examples = Counter(), {}
    worst = 0.
    for i, ((kind, query, truth), (_, hits)) in enumerate(zip(rows, answers, strict=True)):
        result, error = check(hits, truth)
        status[kind + '/' + result] += 1
        worst = max(worst, error or 0.)
        if result != 'ok':
            examples.setdefault(kind + '/' + result, []).append([i, query, truth, hits])
    return dict(counts=status, max_error=worst, witnesses=examples)


def identical(actual, expected):
    """Compare counts and every signed binary64 distance, coordinate and parameter."""
    return actual is not None and len(actual) == len(expected) and all(
        struct.pack('>6d', *a) == struct.pack('>6d', *b) for a, b in zip(actual, expected))


def compare(rows, answers, baseline):
    """Keep a direct SMLib comparison separate from the analytic tolerance checks."""
    targets = [(kind, query, baseline[i][1]) for i, (kind, query, _) in enumerate(rows)]
    if any(truth is None for _, _, truth in targets):
        raise ValueError('unresolved baseline')
    result = report(targets, answers)
    matches = Counter()
    first = {}
    for (kind, _, _), (_, actual), (_, expected) in zip(rows, answers, baseline, strict=True):
        if identical(actual, expected):
            matches[kind] += 1
        else:
            first.setdefault(kind, (actual, expected))
    result['bit_equal'] = sum(matches.values())
    result['bit_equal_by_kind'] = matches
    result['first_bit_difference'] = first
    result['compared'] = len(rows)
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('native')
    parser.add_argument('reference')
    parser.add_argument('smlib')
    parser.add_argument('output', type=Path)
    parser.add_argument('--count', type=int, default=100000)
    parser.add_argument('--compare', type=int, default=2000)
    args = parser.parse_args()
    if not 10 <= args.compare <= args.count:
        parser.error('require 10 <= compare <= count')
    rng = random.Random(37269)
    rows = [sample(rng, i) for i in range(args.count)]
    native = list(run([args.native, '--line-trial'], rows))
    subset = rows[:args.compare]
    with tempfile.TemporaryDirectory() as tmp:
        step = Path(tmp) / 'roof.step'
        step.write_bytes(subprocess.check_output([args.native, '--line-step']))
        ref = list(run([args.reference, '--line-trial', str(step)], subset))
    nv = list(run([args.smlib], rows))
    result = dict(seed=37269, count=args.count, compared=args.compare,
                  authority="NVIDIA USD BRep v1.0.1 SMLib SmSurface::GlobalLineIntersect",
                  tolerance=1e-5, threshold=1e-8, native=report(rows, native),
                  reference=report(subset, ref), smlib=report(rows, nv))
    result['native_vs_smlib'] = compare(rows, native, nv)
    result['rust_vs_smlib'] = compare(subset, ref, nv[:args.compare])
    ranges = rows
    endpoints = list(run([args.native, '--line-ranges'], ranges))
    nv_ends = list(run([args.smlib, '--line-ranges'], ranges))
    result['ranges_vs_smlib'] = compare(ranges, endpoints, nv_ends)
    result['range_counts'] = Counter(len(h[1])//2 for h in nv_ends)
    exact = Counter()
    for i, (kind, _, _) in enumerate(rows):
        if identical(native[i][1], nv[i][1]) and identical(endpoints[i][1], nv_ends[i][1]):
            exact[kind] += 1
    result['bit_equal_both'] = sum(exact.values())
    result['bit_equal_both_by_kind'] = exact
    paired = {}
    for i, (kind, _, truth) in enumerate(subset):
        if not identical(native[i][1], nv[i][1]) or not identical(endpoints[i][1], nv_ends[i][1]):
            continue
        if nv_ends[i][1] or not identical(ref[i][1], nv[i][1]):
            continue
        if any(check(ans[i][1], truth)[0] != 'ok' for ans in (native, ref, nv)):
            continue
        paired.setdefault(kind, []).append((native[i][0], ref[i][0], nv[i][0]))
    result['matched_median_ns'] = {
        name: dict(samples=len(times), native=median(t[0] for t in times),
                   reference=median(t[1] for t in times), smlib=median(t[2] for t in times)) for name, times in paired.items()}
    for key in ('native', 'reference', 'smlib', 'native_vs_smlib', 'rust_vs_smlib', 'ranges_vs_smlib'):
        for label, failures in result[key]['witnesses'].items():
            result[key].setdefault('failed_rows', {})[label] = [row[0] for row in failures]
            del failures[12:]
    args.output.write_text(json.dumps(result, ensure_ascii=False, indent=2, allow_nan=False)+'\n')
    for name in ('native', 'reference', 'smlib', 'native_vs_smlib', 'ranges_vs_smlib'):
        print(name, result[name]['counts'])
    if any(result[k]['bit_equal'] != result[k]['compared']
           for k in ('native_vs_smlib', 'ranges_vs_smlib')):
        raise SystemExit(1)
    if result['native']['witnesses']:
        raise SystemExit(1)


if __name__ == '__main__':
    main()
