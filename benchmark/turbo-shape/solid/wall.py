"""Replay SolidCore mating-plane queries against explicit cross-section measurements."""

import argparse
from collections import Counter, defaultdict
from concurrent.futures import ThreadPoolExecutor
from itertools import islice
import json
from math import isclose, isfinite, sqrt
from pathlib import Path
from random import Random
from statistics import median
import subprocess

SEED = 2580631
FLAT, ROOT, CORNER, BEHIND, OFF, OPEN, PROUD = range(7)
SHAPES = ('plate', 'rib', 'tube', 'channel', 'taper', 'steep', 'hole', 'two_holes',
          'zero_front', 'short_reach', 'thin', 'narrow_slot', 'cylinder', 'round_side',
          'raised', 'two_toes')


def rectangle(lo, hi, bottom, top):
    return [(lo, bottom), (hi, bottom), (hi, top), (lo, top)]


def flatten(items):
    for item in items:
        if isinstance(item, (list, tuple)):
            yield from flatten(item)
        else:
            yield item


def fixture(i, recess=False):
    """Derive the expected readings directly from plate dimensions and cut intervals."""
    rng = Random(SEED + i)
    name = 'recess' if recess else SHAPES[i % len(SHAPES)]
    w = rng.uniform(22., 70.)
    h = rng.uniform(10., 75.)
    t = rng.uniform(.005, .04) if name == 'thin' else rng.uniform(.18, .33)*w
    r = rng.uniform(.15, .31)*w
    depth = 4*t
    axis = (0, 0, 1)
    origin, x, y = (0, 0, .5*h), (1, 0, 0), (0, 0, -1)
    picks = [((.6*w, -2, .5*h), (0, 1, 0))]
    front = 0 if name == 'zero_front' else 3.
    reach = 500.
    rings = [rectangle(-w, w, 0, t)]
    thickness, tube, taper = t, False, False
    inner = []
    verdicts = [FLAT]
    slope = 0.
    if name == 'recess':
        center = rng.uniform(-.72, .72)*w
        half_width = rng.uniform(.02, 1.2)
        a, b = center-half_width, center+half_width
        rings = [[(-w, 0), (w, 0), (w, depth), (b, depth), (b, t),
                  (a, t), (a, depth), (-w, depth)]]
        inner, verdicts = [a, b], [BEHIND, FLAT, BEHIND]
    if name == 'rib':
        rings = [[(-w, 0), (w, 0), (w, t), (r, t), (r, depth), (-r, depth), (-r, t), (-w, t)]]
        inner, verdicts = [-r, r], [FLAT, BEHIND, FLAT]
    if name in ('tube', 'channel'):
        inner = [-w+t, w-t]
        if name == 'tube':
            rings = [rectangle(-w, w, 0, depth), rectangle(-w+t, w-t, t, depth-t)[::-1]]
            tube = True
            verdicts = [BEHIND, FLAT, BEHIND]
        else:
            rings = [[(-w, 0), (w, 0), (w, depth), (w-t, depth), (w-t, t),
                      (-w+t, t), (-w+t, depth), (-w, depth)]]
            verdicts = [BEHIND, FLAT, BEHIND]
    if name in ('taper', 'steep'):
        slope = rng.uniform(.02, .139) if name == 'taper' else rng.uniform(.141, .22)
        t = thickness = .4*w
        rings = [[(-w, 0), (w, 0), (w, t+slope*w), (-w, t-slope*w)]]
        if name == 'steep':
            verdicts, thickness = [BEHIND], 0.
        else:
            taper = True
    if name == 'short_reach':
        reach, thickness, verdicts = .6*t, 0., [BEHIND]
    if name in ('hole', 'two_holes', 'narrow_slot', 'cylinder'):
        thickness = h
        origin, y = (0, 0, 0), (0, 1, 0)
        picks = [((.82*w, .07*w, -2), axis)]
        rings = [rectangle(-w, w, -w, w)]
        if name == 'cylinder':
            rings = []
        elif name == 'two_holes':
            inner = [-.62*w, -.24*w, .24*w, .62*w]
        elif name == 'narrow_slot':
            inner = [.016*w, .018*w]
        else:
            inner = [-r, r]
        for a, b in zip(inner[::2], inner[1::2]):
            rings.append(rectangle(a, b, -.3*w, .3*w)[::-1])
            verdicts.extend([OPEN, FLAT])
    if name == 'raised':
        rings = [[(-w, -1.5), (-r, -1.5), (-r, 0), (w, 0), (w, t), (-w, t)]]
        inner, verdicts = [-r], [PROUD, FLAT]
    if name == 'two_toes':
        rings = [[(-w, 0), (w, 0), (w, depth), (w-t, depth), (w-t, t),
                  (-w+t, t), (-w+t, depth), (-w, depth)]]
        inner, verdicts = [-w+t, w-t], [FLAT, OFF, FLAT]
        picks = [((sign*(w-.5*t), depth+2, .5*h), (0, -1, 0)) for sign in (-1, 1)]
        origin, y = (0, depth, .5*h), (0, 0, 1)
        thickness = depth
    if name == 'round_side':
        rings, thickness = [], 0.
        origin = (0, -w, .5*h)
        picks = [((.2*w, -w-2, .5*h), (0, 1, 0))]
        band = sqrt(2*w*1.e-5-1.e-10)
        inner = [-band, band]
        verdicts = [CORNER, BEHIND, CORNER]

    # Keep all query points clear of geometric and tolerance boundaries.
    bounds = [-1.27*w, -w, *inner, w, 1.27*w]
    values = [OFF, *verdicts, OFF]
    samples = []
    points = []
    for a, b, v in zip(bounds, bounds[1:], values):
        for fraction in (.26, .72):
            at = a+(b-a)*fraction
            points.append((at, 0))
            samples.append((v, (depth if tube else thickness+slope*at) if v == FLAT else 0.))
    lines = [((bounds[0], 0), (bounds[-1], 0)), ((bounds[-1], 0), (bounds[0], 0))]
    payload = [i, h, len(rings), [(len(loop), loop) for loop in rings] if rings else w,
               len(picks), picks, origin, x, y, axis, front, reach, len(points), points, len(lines), lines]
    length = bounds[-1]-bounds[0]
    runs = []
    for ends, states in [(bounds, values), (bounds[::-1], values[::-1])]:
        runs.append([(abs(a-ends[0])/length, v) for a, v in zip(ends, states)])
    expected = (1.e-5, thickness, int(tube), int(taper), samples, runs)
    return name, ' '.join(map(str, flatten(payload)))+'\n', length, expected


def execute(path, batch):
    data = ''.join(case[1] for case in batch)
    result = subprocess.run([path, '--wall-trial'], input=data, text=True, stdout=subprocess.PIPE,
                            check=True)
    for case, row in zip(batch, result.stdout.splitlines(), strict=True):
        parts = iter(row.split())
        assert next(parts) == case[1].split()[0]
        ns = int(next(parts))
        tol = float(next(parts))
        rest = list(parts)
        if not rest:
            yield None, ns
            continue
        it = iter(rest)
        base = tol, float(next(it)), int(next(it)), int(next(it))
        points = [(int(next(it)), float(next(it))) for _ in case[3][4]]
        lines = [[(float(next(it)), int(next(it))) for _ in range(int(next(it)))] for _ in case[3][5]]
        assert not list(it)
        yield (*base, points, lines), ns


def compare(a, b, length):
    """Check every category, depth and run, including the reverse direction."""
    if a is None or b is None:
        return ['refusal']
    errors = []
    for i, key in enumerate(('tolerance', 'thickness', 'tube', 'taper')):
        if not isclose(a[i], b[i], abs_tol=1.e-9):
            errors.append(key)
    if any(v != w or not isclose(x, y, abs_tol=1.e-8)
           for (v, x), (w, y) in zip(a[4], b[4], strict=True)):
        errors.append('points')
    for left, right in zip(a[5], b[5], strict=True):
        if [v for _, v in left] != [v for _, v in right]:
            errors.append('runs')
            break
        if any(not isfinite(x) or not 0 <= x <= 1 or abs(x-y)*length > .0101
               for (x, _), (y, _) in zip(left, right)):
            errors.append('boundary')
            break
    return errors


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('reference')
    parser.add_argument('candidate')
    parser.add_argument('report', type=Path)
    parser.add_argument('--count', type=int, default=1600)
    parser.add_argument('--jobs', type=int, default=1)
    parser.add_argument('--inputs', type=Path)
    parser.add_argument('--timings', type=Path)
    parser.add_argument('--recess', action='store_true', help='stress narrow recessed backs')
    args = parser.parse_args()
    if args.count < 1 or args.jobs < 1:
        parser.error('count and jobs must be positive')
    if args.timings and args.reference == '-':
        parser.error('timing requires a reference binary')
    batches = ([fixture(j, args.recess) for j in range(i, min(i+128, args.count))]
               for i in range(0, args.count, 128))
    diffs, examples = defaultdict(Counter), {}
    chosen = defaultdict(list)
    counts = Counter()

    def run(batch):
        c = list(execute(args.candidate, batch))
        r = list(execute(args.reference, batch)) if args.reference != '-' else c
        return batch, c, r

    completed = 0
    with ThreadPoolExecutor(max_workers=args.jobs) as pool:
        while group := list(islice(batches, args.jobs)):
            for batch, candidate, reference in pool.map(run, group):
                for case, (a, _), (b, _) in zip(batch, candidate, reference, strict=True):
                    name, row, length, expected = case
                    counts[name] += 1
                    checks = [('solid', a, expected)]
                    if args.reference != '-':
                        checks.extend([('rust', b, expected), ('pair', a, b)])
                    matched = True
                    for key, left, right in checks:
                        for error in compare(left, right, length):
                            matched = False
                            label = key+'/'+error
                            diffs[label][name] += 1
                            examples.setdefault(label+'/'+name, dict(input=row.strip(), expected=expected,
                                                                      solid=a, rust=b if args.reference != '-' else None))
                    if matched and len(chosen[name]) < 12:
                        chosen[name].append(case)
                completed += len(batch)
                if completed//5000 != (completed-len(batch))//5000 and completed < args.count:
                    print(f'{completed}/{args.count} scans', flush=True)
    if completed != args.count:
        raise ValueError('Incomplete scan set')
    report = dict(seed=SEED, count=args.count, shapes=counts, differences=diffs, examples=examples)
    args.report.write_text(json.dumps(report, indent=2, allow_nan=False)+'\n')
    print(args.count, dict(diffs), flush=True)
    if args.inputs:
        args.inputs.write_text(''.join(fixture(i, args.recess)[1] for i in range(args.count)))
    if args.timings and args.reference != '-':
        batch = sum(chosen.values(), [])
        raw = defaultdict(lambda: defaultdict(list))
        for i in range(6):
            order = [('solid', args.candidate), ('rust', args.reference)]
            for key, path in order if i%2 else order[::-1]:
                elapsed = defaultdict(list)
                for case, (result, ns) in zip(batch, execute(path, batch), strict=True):
                    assert not compare(result, case[3], case[2])
                    elapsed[case[0]].append(ns)
                if i:
                    for shape, times in elapsed.items():
                        raw[shape][key].append(median(times))
        args.timings.write_text(json.dumps(raw, indent=2)+'\n')
    if diffs:
        raise SystemExit(1)


if __name__ == '__main__':
    main()
