"""Compare five analytic distance queries and five types of sketch placement."""

import argparse
from collections import Counter
import json
from math import cos, sin, dist, hypot, tau, isfinite, atan2
from pathlib import Path
import random
from statistics import median
import subprocess

SEED = 19031
NAMES = ('point', 'segment', 'plane', 'arc', 'ellipse', 'line', 'circular', 'cubic', 'conic', 'bezier')


def basis(rng):
    a, b = rng.uniform(-3., 3.), rng.uniform(-1.5, 1.5)
    return ([cos(a), sin(a), 0.], [-sin(a)*cos(b), cos(a)*cos(b), sin(b)],
            [sin(a)*sin(b), -cos(a)*sin(b), cos(b)])


def cases(count):
    rng = random.Random(SEED)
    for i in range(count):
        kind = i % 10
        x, y, _ = basis(rng)
        u, v, n = basis(rng)
        origin = [rng.uniform(-2., 2.) for _ in range(3)]
        target = [rng.uniform(-5., 5.) for _ in range(3)]
        radius = lambda: rng.uniform(.2, 4.)
        a, b, c, d = radius(), radius(), radius(), radius()
        if (i//10) % 5 == 0:
            b = a
        lo = rng.uniform(-5., 3.)
        hi = lo+(tau if (i//10) % 3 == 0 else rng.uniform(.05, tau))
        angle = rng.uniform(.1, tau)
        if kind == 6 and i//10 % 2:
            angle *= -1
        if i//10 % 11 == 3:
            if kind == 8:
                c = -1.
            if kind in (3, 6):
                angle = 0.
            if kind == 4:
                d = 0.
            if kind in (0, 1, 2):
                hi = lo
        size = rng.randint(4, 11)
        yield [i, kind, *origin, *x, *y, a, b, *target, *u, *v, c, d, *n,
               lo, hi, angle, size, *(rng.uniform(-10., 10.) for _ in range(2*size))]


def encode(rows):
    return ''.join(' '.join(map(str, row))+'\n' for row in rows).encode()


def run(program, rows):
    raw = subprocess.check_output([program, '--analytic-trial'], input=encode(rows))
    results = []
    for line, row in zip(raw.splitlines(), rows, strict=True):
        index, ns, polls, *rest = line.split()
        values = list(map(float, rest))
        if int(index) != row[0] or not all(map(isfinite, values)):
            raise ValueError(('bad record', row[0]))
        results.append((int(ns), int(polls), values))
    return results


def delta(a, b):
    return [x-y for x, y in zip(a, b)]


def dot(a, b):
    return sum(x*y for x, y in zip(a, b))


def at(o, x, y, a, b, t):
    c, s = a*cos(t), b*sin(t)
    return [v+c*p+s*q for v, p, q in zip(o, x, y)]


def audit(row, out):
    """Verify membership, separation, range, bound and a separate grid of feasible pairs."""
    kind = row[1]
    o, x, y, a, b = row[2:5], row[5:8], row[8:11], row[11], row[12]
    q, u, v, c, d = row[13:16], row[16:19], row[19:22], row[22], row[23]
    normal = row[24:27]
    lo, hi, angle, count = row[27:31]
    controls = [row[j:j+2] for j in range(31, 31+count*2, 2)]
    if kind >= 5:
        world = [[z+h*r+k*s for z, r, s in zip(o, x, y)] for h, k in controls]
        if kind == 5:
            return out[0] == 0 and dist(out[1:4], world[0])+dist(out[4:7], world[1]) < 1.e-11
        if kind == 6:
            axis, ref, r, start, end = out[4:7], out[7:10], *out[10:]
            second = [axis[1]*ref[2]-axis[2]*ref[1], axis[2]*ref[0]-axis[0]*ref[2],
                      axis[0]*ref[1]-axis[1]*ref[0]]
            return out[0] == 1 and all(dist(at(world[0], x, y, c, c, lo+t*angle),
                                               at(out[1:4], ref, second, r, r, start+t*(end-start))) < 1.e-10
                                       for t in (0., .25, .5, .75, 1.))
        n = 4 if kind == 7 else 3 if kind == 8 else count
        if out[:2] != [2, n-1] or out[2:2+2*n] != [0.]*n+[1.]*n:
            return False
        for j in range(n):
            pos = 2+2*n+j*4
            if dist(out[pos:pos+3], world[j]) > 1.e-10 or out[pos+3] != (c if kind == 8 and j == 1 else 1.):
                return False
        return True

    t, value, gap, certified = out[:4]
    p, r = out[4:7], out[7:]
    if not (lo <= t <= hi and gap >= 0. and abs(dist(p, r)-value) < 1.e-10
            and dist(at(o, x, y, a, b, t), p) < 1.e-9):
        return False
    if certified and gap > 1.e-9*hypot(a, b)+1.e-14:
        return False
    if kind == 0 and dist(q, r) > 1.e-12:
        return False
    if kind == 1 and dist(q, r)+dist(u, r) > dist(q, u)+1.e-10:
        return False
    if kind == 2 and abs(dot(normal, delta(r, q))) > 1.e-10:
        return False
    if kind in (3, 4):
        w = delta(r, q)
        h, k = dot(w, u)/c, dot(w, v)/(d if kind == 4 else c)
        phi = atan2(k, h) % tau
        if abs(hypot(h, k)-1.) > 1.e-9 or abs(dot(w, normal)) > 1.e-9:
            return False
        if kind == 3 and angle+1.e-10 < phi < tau-1.e-10:
            return False

    feasible = [r]
    for i in range(65):
        f = i/64.
        if kind == 1:
            feasible.append([h+(k-h)*f for h, k in zip(q, u)])
        if kind in (3, 4):
            feasible.append(at(q, u, v, c, d if kind == 4 else c, f*(tau if kind == 4 else angle)))
    for i in range(129):
        test = at(o, x, y, a, b, lo+(hi-lo)*(i/128.))
        distance = abs(dot(normal, delta(test, q))) if kind == 2 else min(dist(test, m) for m in feasible)
        if value-gap > distance+1.e-9:
            return False
    return True


def stationarity(row, out):
    """Measure the one-sided or interior first variation of squared separation."""
    t, value = out[:2]
    tangent = [-row[11]*sin(t)*x+row[12]*cos(t)*y for x, y in zip(row[5:8], row[8:11])]
    slope = dot(tangent, delta(out[4:7], out[7:]))
    if t == row[27]:
        slope = min(slope, 0.)
    if t == row[28]:
        slope = max(slope, 0.)
    return abs(slope)/max(1., hypot(*tangent)*value)


def timings(programs, selected, rounds):
    samples = {k: [[], []] for k in range(5)}
    polls = {item[0][0]: [None, None] for item in selected}
    per_case = {item[0][0]: [[], []] for item in selected}
    selected = [item for item in selected for _ in range(32 if item[0][1] in (0, 2) else 1)]
    rows = [row for row, _, _ in selected]
    if not rows:
        raise ValueError('empty benchmark')
    for idx in range(rounds+1):
        for j in (idx % 2, 1-idx % 2):
            elapsed = Counter()
            for record, (ns, calls, values) in zip(selected, run(programs[j], rows), strict=True):
                if record[j+1] != values:
                    raise ValueError(('unstable', record[0][0]))
                counted = polls[record[0][0]]
                if counted[j] not in (None, calls):
                    raise ValueError(('unstable cancellation count', record[0][0]))
                counted[j] = calls
                elapsed[record[0][1]] += ns
                if idx:
                    per_case[record[0][0]][j].append(ns)
            if idx:
                for k, total in elapsed.items():
                    samples[k][j].append(total)
    result = {}
    for k, (a, b) in samples.items():
        count = sum(row[1] == k for row in rows)
        if count and median(b):
            values = [(median(x), median(y)) for i, (x, y) in per_case.items() if i % 10 == k]
            checks = [v for i, v in polls.items() if i % 10 == k]
            result[NAMES[k]] = dict(reference_polls=[min(x for x, _ in checks), median(x for x, _ in checks), max(x for x, _ in checks)],
                                    candidate_polls=[min(y for _, y in checks), median(y for _, y in checks), max(y for _, y in checks)],
                                    cases=len(values), calls=count,
                                    faster_cases=sum(x > y for x, y in values),
                                    reference_case_median_us=median(x for x, _ in values)/1000,
                                    candidate_case_median_us=median(y for _, y in values)/1000,
                                    reference_us=median(a)/count/1000,
                                    candidate_us=median(b)/count/1000, ratio=median(a)/median(b),
                                    reference_ns=a, candidate_ns=b)
    return dict(rounds=rounds, warmup=1, results=result)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('reference')
    parser.add_argument('candidate')
    parser.add_argument('report', type=Path)
    parser.add_argument('--inputs', type=Path)
    parser.add_argument('--count', type=int, default=1000)
    parser.add_argument('--rounds', type=int, default=5)
    parser.add_argument('--timings', type=Path)
    args = parser.parse_args()
    if args.count < 1 or args.rounds < 1:
        parser.error('count and rounds must be positive')
    rows = list(cases(args.count))
    if args.inputs:
        args.inputs.write_bytes(encode(rows))
    reference = run(args.reference, rows)
    candidate = run(args.candidate, rows)
    stats = {name: Counter() for name in NAMES}
    examples, selected, differences = {}, [], []
    residuals = [[], []]
    maximum = Counter()
    for row, (_, _, a), (_, _, b) in zip(rows, reference, candidate, strict=True):
        i, kind = row[:2]
        group = stats[NAMES[kind]]
        group['cases'] += 1
        flags = []
        invalid = ((i//10 % 11 == 3 and kind in (0, 1, 2, 3, 4, 6, 8))
                   or (kind == 9 and row[30] > 10))
        for name, values in [('reference', a), ('candidate', b)]:
            if bool(values) == invalid or (values and not audit(row, values)):
                flags.append(name+'_audit')
        if bool(a) != bool(b):
            flags.append('only_reference' if a else 'only_candidate')
        elif not a:
            group['both_empty'] += 1
        elif kind >= 5:
            if len(a) != len(b) or any(abs(p-q) > 1.e-8 for p, q in zip(a, b)):
                flags.append('representation')
        else:
            group[['neither_certified', 'candidate_certified_only',
                   'reference_certified_only', 'both_certified'][int(a[3]*2+b[3])]] += 1
            for j, out in enumerate((a, b)):
                residuals[j].append(stationarity(row, out))
            maximum['witness'] = max(maximum['witness'], dist(a[4:7], b[4:7]), dist(a[7:], b[7:]))
            for col, key in enumerate(('parameter', 'distance', 'gap')):
                maximum[key] = max(maximum[key], abs(a[col]-b[col]))
            if abs(a[1]-b[1]) > 1.e-8*max(1., a[1], b[1]):
                flags.append('distance')
            if max(dist(a[4:7], b[4:7]), dist(a[7:], b[7:])) > 1.e-8:
                flags.append('witness')
            if abs(a[0]-b[0]) > 1.e-8:
                flags.append('parameter')
            if a[3] != b[3]:
                flags.append('certification')
            if abs(a[2]-b[2]) > 1.e-8:
                flags.append('gap')
            if stationarity(row, b) > 1.e-8:
                flags.append('candidate_stationarity')
            if not flags and a[3] and i < 1000:
                selected.append((row, a, b))
        if flags:
            differences.append(dict(id=i, fields=flags))
            group['different'] += 1
            for why in flags:
                group[why] += 1
                if len(examples.setdefault(why, [])) < 3:
                    examples[why].append(dict(id=i, reference=a, candidate=b))
        elif a:
            group['matched_success'] += 1
    extrema = {name: dict(maximum=max(r), median=median(r), over_1e_8=sum(x > 1.e-8 for x in r))
               for name, r in zip(('reference', 'candidate'), residuals) if r}
    report = dict(seed=SEED, count=len(rows), stats=stats, max_deltas=maximum,
                  stationarity=extrema, differences=differences, examples=examples)
    args.report.write_text(json.dumps(report, indent=2)+'\n')
    print(stats, flush=True)
    if args.timings:
        perf = timings([args.reference, args.candidate], selected, args.rounds)
        args.timings.write_text(json.dumps(perf, indent=2)+'\n')
    return int(bool(examples))


if __name__ == '__main__':
    raise SystemExit(main())
