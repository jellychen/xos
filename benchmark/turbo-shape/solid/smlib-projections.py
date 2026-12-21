"""Replay seeded SmCurve local operations and independent full-domain DropPoint queries."""

import argparse
from collections import Counter
import hashlib
import json
import math
from pathlib import Path
import random
import statistics
import struct
import subprocess
import tempfile

from importlib.util import module_from_spec, spec_from_file_location

SPEC = spec_from_file_location('curves', Path(__file__).with_name('smlib-curves.py'))
CURVES = module_from_spec(SPEC)
SPEC.loader.exec_module(CURVES)
REFERENCE = 'NVIDIA USD BRep 3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5'
ROW = struct.Struct('=6d')
NAMES = ('minimum', 'maximum', 'normal', 'global')


def cases(count, seed):
    """Emit interior and exterior seeds, hard knots, singular ends and analytic examples."""
    rng = random.Random(seed)
    for i in range(count):
        group = i//16
        degree = i % 16+1
        lo, hi = rng.choice([(0., 1.), (-3., 9.), (8., 8.125), (-250., -2.)])
        width = hi-lo
        mid = lo+width*rng.uniform(.25, .75)
        mult = rng.choice([1, degree, max(1, degree-1)])
        knots = [lo]*(degree+1)
        if group % 4:
            knots += [.5*(lo+mid)] + [mid]*mult + [.5*(mid+hi)]
        knots += [hi]*(degree+1)
        n = len(knots)-degree-1
        scale = rng.choice([.0001, .5, 10., 1.e4])
        poles = []
        for j in range(n):
            w = 1. if group % 3 == 0 else 2.**rng.uniform(-3, 3)
            poles.append(tuple(w*rng.uniform(-scale, scale) for _ in range(3))+(w,))
        a, b = rng.choice([(lo, hi), (lo, mid), (mid, hi), (lo+.1*width, hi-.1*width)])
        guess = rng.choice([lo-width, hi+width, mid, a, b, (a+b)/2., rng.uniform(a, b)])
        target = tuple(rng.uniform(-2.*scale, 2.*scale) for _ in range(3))
        label = 'rational' if group % 3 else 'polynomial'
        if group % 17 == 1:
            label = 'stationary'
            for j in range(1, min(n-1, 2+group % 2)):
                poles[j] = poles[0]
            a, b, guess = lo, hi, lo
        elif group % 17 == 2:
            label = 'on_curve'
            t = rng.choice([lo, hi, mid])
            target = CURVES.de_boor(knots, poles, degree, t)
            a, b, guess = lo, hi, t
        elif group % 17 == 3:
            label = 'closed'
            poles[-1] = poles[0]
        elif group % 17 == 4:
            label = 'short'
            a, b, guess = mid, mid+1.e-8*width, mid
        elif group % 17 == 5:
            label = 'constant'
            poles = [poles[0]] * n
        elif group % 17 == 6:
            label = 'line'
            knots = [lo]*(degree+1)+[hi]*(degree+1)
            poles = [(j/degree, 0., 0., 1.) for j in range(degree+1)]
            target = (rng.uniform(-.25, 1.25), 2., 0.)
            a, b = lo, hi
        yield degree, knots, poles, target, a, b, guess, label


def arcs(count, seed):
    """Quadratic circular arcs with regular, seam, axial and off-plane queries."""
    rng = random.Random(seed)
    for i in range(count):
        spans = 4 if i < 1024 else 1+i % 4
        half = math.pi/4
        poles = [(5.*math.cos(j*half), 5.*math.sin(j*half), 0.,
                  math.cos(half) if j % 2 else 1.) for j in range(2*spans+1)]
        if spans == 4:
            poles[-1] = poles[0]
        knots = [0.]*3+[j/spans for j in range(1, spans+1) for _ in range(2)]+[1.]
        angle = .123*i if i < 2048 else rng.uniform(-math.pi, math.pi)
        label = f'arc{spans}'
        if i >= 2048 and i % 7 == 0:
            angle, label = rng.uniform(-1.e-6, 1.e-6), 'seam'
        target = (7.*math.cos(angle), 7.*math.sin(angle), 11.)
        if i >= 2048 and i % 11 == 0:
            target, label = (0., 0., 11.), 'axial'
        yield 2, knots, poles, target, 0., 1., .5, label


def varied_arcs(count, seed):
    """Unequal sweeps, alternative orientations, translated centers and non-unit domains."""
    rng = random.Random(seed)
    for i in range(count):
        spans = 1+i % 4
        lo, hi = rng.choice([(0., 1.), (-5., 8.), (11., 11.125)])
        sweep = rng.uniform(.15, min(spans*2.8, math.tau))
        half = sweep/(2*spans)
        center = [rng.uniform(-10., 10.) for _ in range(3)]
        radius = rng.choice([.1, 5., 100.])
        spin = rng.uniform(-math.pi, math.pi)
        tilt = rng.uniform(-math.pi, math.pi)
        poles = []
        for j in range(2*spans+1):
            angle = spin+j*half
            w = math.cos(half) if j % 2 else 1.
            v = math.sin(angle)*radius
            offsets = (math.cos(angle)*radius, v*math.cos(tilt), v*math.sin(tilt))
            poles.append(tuple(w*c+d for c, d in zip(center, offsets))+(w,))
        knots = [lo]*3+[lo+(hi-lo)*j/spans for j in range(1, spans) for _ in range(2)]+[hi]*3
        target = tuple(c+rng.uniform(-3.*radius, 3.*radius) for c in center)
        yield 2, knots, poles, target, lo, hi, (lo+hi)/2., f'tilted{spans}'


def refined_arcs(count, seed):
    """Insert a simple knot in a quadratic Bezier arc before projection."""
    for i, (degree, knots, poles, target, a, b, guess, _) in enumerate(varied_arcs(count, seed)):
        left = 2*(i % ((len(poles)-1)//2))
        lo, hi = knots[left+2], knots[left+3]
        t = lo+(hi-lo)*(.19+.1*(i % 7))
        fraction = (t-lo)/(hi-lo)
        controls = poles[left:left+3]
        poles[left+1:left+2] = [tuple((1.-fraction)*u+fraction*v for u, v in zip(p, q))
                                 for p, q in zip(controls, controls[1:])]
        knots.insert(left+3, t)
        yield degree, knots, poles, target, a, b, guess, 'inserted'


def sampled_minimum(knots, poles, degree, target):
    """Each distance at a knot or grid station is an upper bound on the true minimum."""
    lo, hi = knots[0], knots[-1]
    stations = sorted(set(knots).union(lo+(hi-lo)*j/32 for j in range(1, 32)))
    return min(math.dist(target, CURVES.de_boor(knots, poles, degree, t)) for t in stations)


def digest(path):
    value = hashlib.sha256()
    with path.open('rb') as stream:
        for block in iter(lambda: stream.read(1048576), b''):
            value.update(block)
    return value.hexdigest()


def write_input(path, count, seed, modes, generator=cases):
    with path.open('w') as output:
        for degree, knots, poles, target, a, b, guess, _ in generator(count, seed):
            data = (degree, len(poles), *knots, *(x for p in poles for x in p),
                    *target, a, b, guess)
            for mode in modes:
                print(*data, mode, file=output)


def compare(source, native, reference, count, seed, modes, generator):
    """Record full bit differences and independently evaluate every accepted position."""
    errors, accepted, checked, failed = Counter(), Counter(), Counter(), Counter()
    breakdown, examples, maxima = Counter(), {}, Counter()
    statuses, misses, first_miss = Counter(), Counter(), {}
    missed_indices = {'native': [], 'reference': []}
    with native.open('rb') as mine, reference.open('rb') as original:
        for i, case in enumerate(generator(count, seed)):
            degree, knots, poles, target, a, b, _, label = case
            for mode in modes:
                name = NAMES[mode]
                x, y = mine.read(ROW.size), original.read(ROW.size)
                p, q = ROW.unpack(x), ROW.unpack(y)
                checked[name] += 1
                if not all(map(math.isfinite, p+q)):
                    raise ValueError((i, name, 'nonfinite'))
                if x != y:
                    errors[name] += 1
                    breakdown[name+'_'+label] += 1
                    examples.setdefault(name, dict(index=i, native=p, reference=q))
                for key, result in (('native', p), ('reference', q)):
                    if result[0] < 0:
                        statuses[key+'_error'] += 1
                    elif not result[0]:
                        statuses[key+'_empty'] += 1
                if mode == 3 and (p[0] > 0 or q[0] > 0):
                    bound = sampled_minimum(knots, poles, degree, target)
                    for key, result in (('native', p), ('reference', q)):
                        scale = max(1., math.hypot(*target), math.hypot(*result[3:]))
                        if result[0] > 0 and result[2] > bound+1.e-8*scale:
                            misses[key] += 1
                            missed_indices[key].append(i)
                            first_miss.setdefault(key, dict(index=i, bound=bound, result=result))
                if p[0] <= 0:
                    continue
                accepted[name] += 1
                t, dist = p[1:3]
                low, high = (knots[0], knots[-1]) if mode == 3 else (a, b)
                point = CURVES.de_boor(knots, poles, degree, t)
                size = max(1., math.hypot(*target), math.hypot(*point))
                err = max(math.dist(point, p[3:]), abs(math.dist(point, target)-dist))/size
                maxima[name] = max(maxima[name], err)
                if err > 1.e-10 or not low <= t <= high:
                    failed[name] += 1
        if mine.read(1) or original.read(1):
            raise ValueError('extra projections')
    return dict(reference=REFERENCE, seed=seed, count=count, samples=checked, accepted=accepted,
                different=errors, by_category=breakdown, examples=examples,
                shape=dict(failed=failed, maximum_scaled=maxima),
                dataset=generator.__name__, statuses=statuses,
                sampled_minimum=dict(misses=misses, indices=missed_indices, examples=first_miss),
                input_sha256=digest(source), reference_sha256=digest(reference),
                native_sha256=digest(native))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('native', type=Path)
    parser.add_argument('reference', type=Path)
    parser.add_argument('report', type=Path)
    parser.add_argument('--seed', type=int, default=84433)
    parser.add_argument('--count', type=int, default=10000)
    parser.add_argument('--runs', type=int, default=1)
    parser.add_argument('--global-only', action='store_true')
    group = parser.add_mutually_exclusive_group()
    group.add_argument('--arcs', action='store_true')
    group.add_argument('--varied-arcs', action='store_true')
    group.add_argument('--refined-arcs', action='store_true')
    args = parser.parse_args()
    generator = varied_arcs if args.varied_arcs else arcs if args.arcs else cases
    if args.refined_arcs:
        generator = refined_arcs
    if min(args.runs, args.count) <= 0:
        parser.error('positive count and runs required')
    modes = (3,) if args.global_only or generator != cases else (0, 1, 2)
    with tempfile.TemporaryDirectory() as tmp:
        source, native, reference = (Path(tmp)/key for key in ('input', 'native', 'reference'))
        write_input(source, args.count, args.seed, modes, generator)
        times = {'native': [], 'reference': []}
        for i in range(args.runs):
            order = [('native', args.native, native), ('reference', args.reference, reference)]
            for key, binary, path in (reversed(order) if i % 2 else order):
                values = subprocess.check_output([binary, source, path]).splitlines()
                times[key].append(sum(map(float, values))/1.e6)
            if i and (digest(native), digest(reference)) != hashes:
                raise ValueError('nondeterministic projection output')
            if i:
                continue
            report = compare(source, native, reference, args.count, args.seed, modes, generator)
            hashes = report['native_sha256'], report['reference_sha256']
            if report['different'] or report['shape']['failed'] or report['sampled_minimum']['misses']:
                break
        if args.runs > 1 and len(times['native']) == args.runs:
            report['milliseconds'] = times
            report['median_ms'] = {k: statistics.median(v[1:]) for k, v in times.items()}
        args.report.write_text(json.dumps(report, indent=2, allow_nan=False)+'\n')
        print(report['samples'], report['different'], report['shape'], report.get('median_ms'))
        if report['different'] or report['shape']['failed'] or report['sampled_minimum']['misses']:
            print(report['examples'], report['sampled_minimum']['misses'],
                  report['sampled_minimum']['examples'])
            raise SystemExit(1)


if __name__ == '__main__':
    main()
