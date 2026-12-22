"""Replay long and mixed full breaks against the native single-knot driver."""

import argparse
from collections import Counter
import math
import json
from pathlib import Path
import random
import runpy
import statistics
import struct
import subprocess
import tempfile
from types import SimpleNamespace

KNOTS = runpy.run_path(str(Path(__file__).with_name('smlib-knots.py')))
EDIT = KNOTS['EDIT']
DIGEST = KNOTS['SHARED']['digest']


def mixed(seed, count):
    """Mix full and partial breaks, changing minima, and repeated removals."""
    rng = random.Random(seed)
    for index in range(count):
        p = 1 + index % 16
        size = rng.randrange(3, 33)
        kind = (index // 16) % 8
        knots = [-2.] * (p + 1)
        for j, t in enumerate(sorted(rng.sample(range(-1023, 1024), size - 1))):
            copies = rng.randint(1, p) if j % 3 == 1 else p
            knots.extend([t / 512.] * copies)
        knots.extend([2.] * (p + 1))
        n = len(knots) - p - 1
        net = []
        for i in range(n):
            g = math.fsum(knots[i + 1:i + p + 1]) / p
            w = (1., 1.5 + .25 * g, rng.uniform(.1, 2.), 1., .1 + i / n,
                 2. - i / n, .125 if i == n // 2 else 1., 1.)[kind]
            if kind < 2:
                net.append((g, 2. * g - .5, .25, w))
            else:
                net.append((g * w, rng.uniform(-1., 1.) * w, rng.uniform(-1., 1.) * w, w))
        tol = (1.e-8, 1.e-8, .25, 0., 1., 2., 10., .75)[kind]
        yield (p, 0, knots, [], net), tol


def long_curves(size):
    """Cubic polynomial and rational chains with known equal endpoint tangents."""
    for weighted in (False, True):
        knots = [0.] * 4
        net = []
        for i in range(size + 1):
            if 0 < i < size:
                knots.extend([i / size] * 3)
            y = ((i * 13) % 17 - 8) / 16.
            w = 1. + ((i * 7) % 19) / 32. if weighted else 1.
            for shift in (-1, 0, 1):
                if (not i and shift < 0) or (i == size and shift > 0):
                    continue
                net.append(((i + shift * .25) * w / size, y * w, shift * w / 16., w))
        knots.extend([1.] * 4)
        yield (3, 0, knots, [], net), 1.e-10


def encode(path, cases):
    with path.open('wb') as stream:
        for (p, _, knots, _, net), tolerance in cases:
            stream.write(KNOTS['HEADER'].pack(p, len(knots), 4, 0, 0, 0., tolerance))
            stream.write(KNOTS['SHARED']['pack'](knots))
            stream.write(b''.join(EDIT['POLE'].pack(*pole) for pole in net))


def legacy(name, seed):
    """Replay the original SolidCore joint corpus with both weight conventions."""
    args = SimpleNamespace(joints=name, count=4096, seed=seed)
    for source, op, _, _, tolerance, _ in KNOTS['fixtures'](args):
        assert op == 4
        yield source, tolerance


def inspect(path, safety, cases, long):
    """Check the edited space and independently evaluate all long-chain spans."""
    stats = Counter()
    peak = 0.
    worst = {}
    with path.open('rb') as stream, safety.open('rb') as guards:
        for index, (source, tol) in enumerate(cases):
            p, _, knots, _, net = source
            raw, result = KNOTS['read'](stream, 4)
            certified, bound = struct.unpack('=?d', guards.read(9))
            record, guarded = EDIT['read'](guards)
            different = raw[4:] != record
            stats['guard_different'] += different
            stats['certified'] += certified
            if (not guarded or not 0. <= bound <= tol or guarded[0] != p or
                    guarded[4][0] != net[0] or guarded[4][-1] != net[-1] or
                    any(h[3] <= 0. for h in guarded[4]) or Counter(guarded[2]) - Counter(knots)):
                raise ValueError(('invalid guard', index, bound))
            stats['curves'] += 1
            stats['controls'] += len(net)
            if not result or result[0] != p or result[4][0] != net[0] or result[4][-1] != net[-1]:
                raise ValueError(('invalid result', index))
            before, after = Counter(knots), Counter(result[2])
            removed = before - after
            if after - before or any(before[t] != p for t in removed):
                raise ValueError(('edited a non-joint', index))
            if any(h[3] <= 0. for h in result[4]):
                raise ValueError(('nonpositive weight', index))
            stats['removed'] += sum(removed.values())
            stats['changed'] += bool(removed)
            if long and (len(removed) != len(before) - 2 or set(removed.values()) != {1}):
                raise ValueError(('expected one removal per joint', index))
            if not removed and not different:
                if result != source:
                    raise ValueError(('changed retained controls', index))
                continue
            breaks = sorted(before)
            stations = [a + (b - a) * j / 4 for a, b in zip(breaks, breaks[1:])
                        for j in range(4)] + [breaks[-1]]
            gap = guarded_gap = 0.
            for t in stations:
                actual = EDIT['point'](source, t, 0.)
                delta = math.dist(actual, EDIT['point'](result, t, 0.))
                guard_delta = (math.dist(actual, EDIT['point'](guarded, t, 0.))
                               if different else delta)
                if not math.isfinite(delta + guard_delta):
                    raise ValueError(('nonfinite displacement', index, t))
                gap = max(gap, delta)
                guarded_gap = max(guarded_gap, guard_delta)
            stats['samples'] += len(stations)
            stats['sample_over_budget'] += gap > tol
            stats['guard_over_budget'] += guarded_gap > tol
            if gap > peak:
                peak = gap
                worst = dict(index=index, tolerance=tol, guarded_gap=guarded_gap)
            if guarded_gap > bound + 1.e-12 or ((long or certified) and gap > tol):
                raise ValueError(('invalid displacement', index, gap, guarded_gap, tol, bound))
        if stream.read(1) or guards.read(1):
            raise ValueError('trailing record')
    return dict(stats, max_sample_gap=peak, worst=worst)


def replay(folder, cases, executables, rounds, long):
    source = folder / 'input'
    encode(source, cases)
    output = folder / 'output'
    times = {name: [] for name in executables}
    hashes = {}
    for run in range(rounds + 1):
        for name in (reversed(executables) if run % 2 else executables):
            if name == 'sanitized' and run:
                continue
            elapsed = int(subprocess.check_output([executables[name], source, output]))
            digest = DIGEST(output)
            if hashes and digest != next(iter(hashes.values())):
                raise ValueError(('binary mismatch', name, run, digest, hashes))
            hashes[name] = digest
            if run:
                times[name].append(elapsed / 1.e6)
    safety = folder / 'safety'
    checked = {}
    for name, program in executables.items():
        if name == 'reference':
            continue
        subprocess.check_output([program, source, output, safety])
        if DIGEST(output) != hashes[name]:
            raise ValueError(('guard changed raw output', name))
        checked[name] = DIGEST(safety)
    if len(set(checked.values())) != 1:
        raise ValueError(('inconsistent safety results', checked))
    return dict(input_sha256=DIGEST(source), output_sha256=hashes, checked_sha256=checked,
                checks=inspect(output, safety, cases, long), milliseconds=times,
                median_ms={key: statistics.median(v) for key, v in times.items() if v})


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('native', type=Path)
    parser.add_argument('reference', type=Path)
    parser.add_argument('report', type=Path)
    parser.add_argument('--previous', type=Path)
    parser.add_argument('--parallel', type=Path)
    parser.add_argument('--sanitized', type=Path)
    parser.add_argument('--count', type=int, default=4096)
    parser.add_argument('--seed', type=int, default=952781)
    parser.add_argument('--rounds', type=int, default=5)
    args = parser.parse_args()
    if args.rounds < 0 or args.count < 1:
        parser.error('expected nonnegative timing rounds and positive curve count')
    programs = {name: vars(args)[name] for name in
                ('reference', 'previous', 'native', 'parallel', 'sanitized') if vars(args)[name]}
    report = dict(reference=KNOTS['SHARED']['REFERENCE'], seed=args.seed)
    with tempfile.TemporaryDirectory() as temp:
        for name, seed in (('regular', 549133), ('irregular', 928714)):
            report[name] = replay(Path(temp), list(legacy(name, seed)), programs, args.rounds, False)
            print(name, report[name]['checks'], flush=True)
        for size in (0, 256, 1024, 4096, 8192):
            cases = list(long_curves(size) if size else mixed(args.seed, args.count))
            key = str(size) if size else 'mixed'
            result = replay(Path(temp), cases, programs, args.rounds, bool(size))
            report[key] = result
            print(key, result['checks'], result['median_ms'], flush=True)
    args.report.write_text(json.dumps(report, indent=2, allow_nan=False) + '\n')
    if any(row['checks']['sample_over_budget'] or row['checks']['guard_over_budget']
           for row in report.values() if isinstance(row, dict)):
        raise SystemExit('Raw or guarded output exceeded the sampled displacement budget.')


if __name__ == '__main__':
    main()
