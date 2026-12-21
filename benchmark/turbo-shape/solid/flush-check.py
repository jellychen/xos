"""Verify flush contacts against SolidCore and independent open-set overlap tests."""

import argparse
from collections import Counter
from concurrent.futures import ThreadPoolExecutor
from hashlib import sha256
import json
import math
from pathlib import Path
import random
import statistics
import subprocess


def pairs(seed, count):
    rng = random.Random(seed)
    for i in range(count):
        s = 2 ** rng.uniform(-1, 5)
        x, y = rng.uniform(-100, 100), rng.uniform(-100, 100)
        family = i % 20
        target = (0, x, y, 0., 10*s, 10*s, s)
        tool = (0, x+s, y+s, s, 4*s, 2*s, s)
        if family <= 4:
            k = (0, 1, 2, 3, 4)[family]
            tool = (k, x+rng.uniform(-6, 11)*s, y+rng.uniform(-6, 11)*s, s,
                    rng.uniform(1, 8)*s, rng.uniform(.1, .8)*s, s)
        elif family == 5:
            tool = (0, x+10*s, y+s, s, 2*s, s, s)
        elif family == 6:
            tool = (0, x+10*s, y+10*s, s, s, s, s)
        elif family == 7:
            tool = (0, x-3*s, y+s, s, 36*s, .5*s, s)
        elif family == 8:
            tool = (0, x+10*s, y+2*s, .2*s, 2*s, 3*s, .4*s)
        elif family == 9:
            tool = (0, x+s, y+s, s+.0003, s, s, s)
        elif family == 10:
            tool = (0, x+s, y+s, 1.1*s, 7*s, 7*s, s)
        elif family == 11:
            tool = (0, x+s, y+s, .7*s, 7*s, 7*s, s)
        elif family == 12:
            target = (4, x, y, 0., 10*s, 10*s, s)
            tool = (0, x+3*s, y+3*s, s, 4*s, 4*s, s)
        elif family == 13:
            target = (4, x, y, 0., 10*s, 10*s, s)
            tool = (4, x, y, s, 10*s, 10*s, s)
        elif family == 14:
            target = (3, x, y, 0., 10*s, 10*s, s)
            tool = (1, x+7*s, y+7*s, s, 2*s, 2*s, s)
        elif family == 15:
            target = (1, x, y, 0., 3*s, 3*s, s)
            tool = (1, x+rng.uniform(2, 7)*s, y, s, 2*s, 2*s, s)
        elif family == 16:
            tool = (1, x+12*s, y+5*s, s, 2*s, 2*s, s)
        elif family == 17:
            target = (2, x, y, 0., 5*s, 3*s, s)
            tool = (0, x-10*s, y+1.7*s, s, 14*s, .25*s, s)
        elif family == 18:
            tool = (0, x+10*s-.0001, y+s, s, s, 2*s, s)
        else:
            tool = (4, x-5*s, y+3*s, s, 20*s, 3*s, s)
        yield target, tool


def pieces(shape, top):
    kind, x, y, _, w, h, _ = shape
    if kind in (1, 2):
        return [(x, y, h if top and kind == 2 else w)]
    if kind == 3:
        return [(x, y, x+w, y+.4*h), (x, y+.4*h, x+.4*w, y+h)]
    if kind == 4:
        return [(x, y, x+w, y+.2*h), (x, y+.8*h, x+w, y+h),
                (x, y, x+.2*w, y+h), (x+.8*w, y, x+w, y+h)]
    return [(x, y, x+w, y+h)]


def overlap(a, b):
    if len(a) > len(b):
        return overlap(b, a)
    if len(a) == len(b) == 4:
        return all(min(a[i+2], b[i+2])-max(a[i], b[i]) > 1.e-10 for i in range(2))
    if len(b) == 3:
        return math.hypot(a[0]-b[0], a[1]-b[1]) < a[2]+b[2]-1.e-10
    return math.hypot(*(max(b[i]-a[i], 0., a[i]-b[i+2]) for i in range(2))) < a[2]-1.e-10


def truth(i, target, tool):
    k, x, y, z, w, h, depth = tool
    if k in (1, 2):
        area, center = math.pi*w*w, (x, y, z)
    else:
        t = .3875 if k == 3 else .5
        area = w*h*(.64 if k in (3, 4) else 1.)
        center = (x+t*w, y+t*h, z)
    if i % 20 == 8:
        return area, center, (x, y+.5*h, z+.5*depth)
    if i % 20 in (10, 11):
        return area, center, None
    match = any(overlap(a, b) for a in pieces(target, True) for b in pieces(tool, False))
    return area, center, center if match else None


def run(app, lines):
    data = ''.join(lines)
    output = subprocess.check_output([app], input=data, text=True)
    rows = output.splitlines()
    if len(rows) != len(lines):
        raise ValueError('truncated result')
    return rows


def measure(apps, lines, hashes):
    """Alternate isolated processes and check every timed result against the validated run."""
    warmup = min(40, len(lines))
    measurements = {name: [] for name in apps}
    for iteration in range(6):
        for name in (apps if iteration % 2 == 0 else reversed(apps)):
            rows = run(apps[name], lines[:warmup] + lines)[warmup:]
            digest = sha256()
            elapsed = []
            for i, row in enumerate(rows):
                fields = row.split()
                if int(fields[0]) != i:
                    raise ValueError('timed queries reordered')
                elapsed.append(int(fields[1]))
                digest.update((' '.join(fields[2:])+'\n').encode())
            if digest.hexdigest() != hashes[name]:
                raise ValueError('timed output drift')
            measurements[name].append(sum(elapsed))
    return dict(warmup=warmup, total_ns=measurements, median_ns_per_call={
        name: statistics.median(samples)/len(lines) for name, samples in measurements.items()})


def compare(args):
    cases = list(pairs(args.seed, args.count))
    lines = [' '.join(map(str, (i, *a, *b)))+'\n' for i, (a, b) in enumerate(cases)]
    native = run(args.local, lines)
    digest = sha256(''.join(lines).encode()).hexdigest()
    if args.replay:
        record = json.loads(args.replay.read_text())
        if digest != record['input']:
            raise ValueError('reference input mismatch')
        rust = record['rows']
    else:
        with ThreadPoolExecutor(max_workers=args.jobs) as pool:
            blocks = (lines[i:i+256] for i in range(0, len(lines), 256))
            rust = [row for block in pool.map(lambda x: run(args.rust, x), blocks) for row in block]
        if args.save:
            args.save.write_text(json.dumps(dict(input=digest, rows=rust)))
    errors, examples, counts = Counter(), {}, Counter()
    maximum = dict(area_relative=0., centroid=0., point=0.)
    times = [[], []]
    hashes = [sha256(), sha256()]
    for i, ((a, b), own, ref) in enumerate(zip(cases, native, rust, strict=True)):
        area, center, expected = truth(i, a, b)

        def bad(name):
            errors[name] += 1
            examples.setdefault(name, [i, a, b, expected, own, ref])

        points = []
        for j, (row, name) in enumerate(((own, 'local'), (ref, 'rust'))):
            fields = row.split()
            if int(fields[0]) != i:
                raise ValueError('reordered response')
            times[j].append(int(fields[1]))
            hashes[j].update((' '.join(fields[2:])+'\n').encode())
            if not j:
                da = abs(float(fields[2])-area)/area
                dc = math.dist(list(map(float, fields[3:6])), center)
                maximum['area_relative'] = max(maximum['area_relative'], da)
                maximum['centroid'] = max(maximum['centroid'], dc)
                if not (da < 1.e-8 and dc < 1.e-7):
                    bad('properties')
                fields = fields[4:]
            n = int(fields[2])
            if len(fields) != 3+3*max(0, n):
                raise ValueError('invalid point count')
            point = tuple(map(float, fields[3:]))
            counts[f'{name}_{n}'] += 1
            if n != int(expected is not None) or (n == 1 and not math.dist(point, expected) <= 1.e-7):
                bad(name+'_geometry')
            points.append((n, point))
        if points[0][0] != points[1][0]:
            bad('count')
        elif points[0][0] > 0:
            gap = math.dist(points[0][1], points[1][1])
            maximum['point'] = max(maximum['point'], gap)
            if not gap <= 1.e-7:
                bad('coordinates')
    result = dict(solidcraft='2e34587e1c246dbce92b509ae07a7022344798c8', seed=args.seed,
                  cases=len(lines), counts=counts, errors=errors, maximum=maximum,
                  sha256=dict(input=digest, native=hashes[0].hexdigest(), rust=hashes[1].hexdigest()),
                  examples=examples)
    if args.timing and not errors:
        result['timing'] = measure(dict(native=args.local, rust=args.rust), lines, result['sha256'])
        if args.previous:
            baseline = Path(__file__).parent/'results/release/flush-time-before.json'
            prior = json.loads(baseline.read_text())
            if (prior['errors'] or prior['sha256']['input'] != digest or
                    prior['sha256']['rust'] != result['sha256']['rust']):
                raise ValueError('different reference or fixtures for previous build')
            expected = dict(native=result['sha256']['native'], previous=prior['sha256']['native'])
            result['local_timing'] = measure(dict(native=args.local, previous=args.previous),
                                             lines, expected)
            result['local_timing']['previous_sha256'] = expected['previous']
            print(result['local_timing'])
        print(result['timing'])
    args.output.write_text(json.dumps(result, indent=2)+'\n')
    print(len(cases), counts, errors, maximum)
    if not args.replay:
        print('Validation pass, median query ns', [statistics.median(t) for t in times])
    return bool(errors)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('local', 'rust', 'output'):
        parser.add_argument(name, type=Path)
    parser.add_argument('--seed', type=int, default=762378)
    parser.add_argument('--count', type=int, default=100000)
    parser.add_argument('--jobs', type=int, default=4)
    parser.add_argument('--save', type=Path)
    parser.add_argument('--replay', type=Path)
    parser.add_argument('--timing', action='store_true', help='six alternating single-process trials')
    parser.add_argument('--previous', type=Path, help='also time the build before circular trims')
    args = parser.parse_args()
    if args.previous and not args.timing:
        parser.error('--previous requires --timing')
    if args.count <= 0 or args.jobs <= 0 or (args.timing and (args.replay or args.jobs != 1)):
        parser.error('use positive counts and --jobs 1 without --replay for timing')
    raise SystemExit(compare(args))
