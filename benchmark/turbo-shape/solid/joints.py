"""Check complete spline edits against SolidCore and evaluate returned shapes independently."""

import argparse
from bisect import bisect_right
from collections import Counter
import json
from math import dist, isfinite
from pathlib import Path
import random
from statistics import median
import subprocess

SEED = 549133
OPS = """curve_distance spline_distance_bound without_smooth_joints rational_joints
degree_reduced set_degree join_curves fit_spline_bounds bezier_chains rebuild_within
rational_join join_bezier_pieces""".split()
TIMED = (1, 7, 9, 2)


def halves(net):
    left, right = [net[0]], [net[-1]]
    while len(net) > 1:
        net = [[(x+y)*.5 for x, y in zip(a, b)] for a, b in zip(net, net[1:])]
        left.append(net[0])
        right.append(net[-1])
    return left, right[::-1]


def cases(count, seed=SEED, irregular=False):
    rng = random.Random(seed)
    for i in range(count):
        d = rng.randint(1, 7)
        kind = i % 8
        size = rng.randint(2, 5)
        m = d if kind < 4 else rng.randint(1, d)
        n = d+1+(size-1)*m
        xyz = lambda: [rng.uniform(-2., 2.) for _ in range(3)]
        p = [[j*.25, *xyz()[1:], rng.uniform(.5, 2.)] for j in range(n)]
        if kind < 3:
            size = 2 if kind == 0 else 4
            pieces = [p[:d+1]]
            if kind == 2:
                pieces = [[[x*w, y*w, z*w, w] for x, y, z, w in pieces[0]]]
            while len(pieces) < size:
                pieces = [child for poly in pieces for child in halves(poly)]
            p = [pieces[0][0]] + [v for poly in pieces for v in poly[1:]]
            if kind == 2:
                p = [[x/w, y/w, z/w, w] for x, y, z, w in p]
            else:
                for point in p:
                    point[3] = 1.
            n = len(p)
        if kind == 3:
            for j in range(d, n-1, d):
                p[j+1][:3] = [2*x-y for x, y in zip(p[j][:3], p[j-1][:3])]
        breaks = [j/size for j in range(1, size)]
        if irregular and kind >= 3:
            breaks = sorted(x/1024. for x in rng.sample(range(1, 1024), size-1))
        knots = [0.]*(d+1) + [x for x in breaks for _ in range(m)] + [1.]*(d+1)
        degree = rng.randint(2, 5)
        mask = (i//8) % 4
        tol = [1.e-6, 1.e-9, 1.e-4, .01][(i//32) % 4]
        budget = [1.2, .7, .35, .18][i % 4]
        cubic = [p[-1][:3], xyz(), xyz(), xyz()]
        if i % 11 == 3:
            cubic[0] = p[0][:3]
        if i % 11 == 4:
            cubic[0] = xyz()
        cubics = [cubic]
        for j in range(2):
            a, b = cubics[-1][-2:]
            follow = [2*y-x for x, y in zip(a, b)]
            cubics.append([b, follow, xyz(), xyz()])
        loose = [[v[:2] for v in c] for c in cubics]
        loose.extend([[[j*3+k, 10.] for k in range(4)] for j in range(3)])
        if i % 5 == 0:
            loose[-1][1] = loose[-1][0][:]
        if i % 5 == 1:
            loose[-1][1][1] += .125
        if i % 5 == 2:
            loose[-1][0][0] += tol*.2
        for piece in loose:
            if rng.randrange(2):
                piece.reverse()
        rng.shuffle(loose)
        data = [i, d, n, degree, tol, budget, mask, *knots]
        for net in [p, *cubics, *loose]:
            data.extend(x for h in net for x in h)
        yield data


def encode(rows):
    return ''.join(' '.join(map(str, r))+'\n' for r in rows).encode()


def run(exe, data, count):
    raw = subprocess.check_output([exe, '--joint-trial'], input=data)
    lines = raw.splitlines()
    if len(lines) != count*len(OPS):
        raise ValueError(f'expected {count*len(OPS)} records, got {len(lines)}')
    for index, line in enumerate(lines):
        i, j, *fields = line.split()
        if (int(i), int(j)) != divmod(index, len(OPS)):
            raise ValueError('out of order')
        row = list(map(float, fields))
        if not all(map(isfinite, row)):
            raise ValueError('nonfinite output')
        yield row


def compare(a, b):
    if not a and not b:
        return 'both_empty', 0.
    if not a or not b:
        return 'refusal', 0.
    if len(a) != len(b):
        return 'size', 0.
    err = max(abs(x-y)/max(1., abs(x), abs(y)) for x, y in zip(a, b))
    return ('agree' if err <= 1.e-8 else 'numeric'), err


def evaluator(knots, poles):
    """Evaluate independently using homogeneous de Boor recursion."""
    d = len(knots)-len(poles)-1
    if d < 1 or any(x > y for x, y in zip(knots, knots[1:])) or any(p[-1] <= 0. for p in poles):
        raise ValueError('invalid output spline')

    def sample(t):
        i = min(len(poles)-1, bisect_right(knots, t)-1)
        if not knots[d] <= t <= knots[-1-d]:
            raise ValueError('point outside domain')
        row = poles[i-d:i+1]
        for level in range(1, d+1):
            for j in range(d, level-1, -1):
                left = knots[i-d+j]
                alpha = (t-left)/(knots[i+1+j-level]-left)
                row[j] = [(1.-alpha)*a+alpha*b for a, b in zip(row[j-1], row[j])]
        return [x/row[d][3] for x in row[d][:3]]

    return sample


def unpack(values):
    count, length = map(int, values[:2])
    knots = values[2:2+length]
    h = values[2+length:2+length+4*count]
    if len(h) != 4*count:
        raise ValueError('truncated control polygon')
    return knots, evaluator(knots, [h[j:j+4] for j in range(0, len(h), 4)])


def elevation_error(row, values):
    """Compare each nonempty input interval to the reconstructed elevated curve."""
    d, n = row[1:3]
    start = 8+d+n
    knots = row[7:start]
    source = evaluator(knots, [row[i:i+3]+[1.] for i in range(start, start+4*n, 4)])
    _, result = unpack(values)
    worst, samples = 0., 0
    for a, b in zip(knots, knots[1:]):
        if a < b:
            for i in range(4097):
                t = a+(b-a)*i/4096.
                worst = max(worst, dist(source(t), result(t)))
                samples += 1
    return dict(samples=samples, maximum=worst)


def audit(row, out, checks, failures):
    """Reconstruct edits from complete output data without the native spline evaluators."""
    i, d, n, degree, tol, budget, mask = row[:7]
    k = row[7:8+n+d]
    offset = 8+n+d
    points = [row[j:j+4] for j in range(offset, offset+4*n, 4)]
    offset += 4*n
    controls = [row[j:j+3]+[1.] for j in range(offset, offset+36, 3)]
    cubics = [evaluator([0.]*4+[1.]*4, controls[j:j+4]) for j in range(0, 12, 4)]
    source = evaluator(k, [p[:3]+[1.] for p in points])
    weighted = evaluator(k, [[x*w, y*w, z*w, w] for x, y, z, w in points])
    grid = sorted(set(k+[j/16. for j in range(17)]))
    samples = [source(t) for t in grid]
    first = [cubics[0](t) for t in grid]

    def check(key, ok):
        checks[key] += 1
        if not ok:
            failures.setdefault(key, []).append(i)

    # Reconstruct the distance from the cubic to the straight segment at common parameters.
    chord_gap = 0.
    for j, sample in enumerate(cubics):
        a, b = controls[4*j], controls[4*j+3]
        for t in (0., .125, .25, .5, .75, .875, 1.):
            chord = [(1.-t)*x+t*y for x, y in zip(a[:3], b[:3])]
            chord_gap = max(chord_gap, dist(sample(t), chord))
    check('fit_spline_bounds', len(out[7]) == 2 and .013-1.e-14 <= out[7][0] <= .013+1.e-12
          and chord_gap <= out[7][1]+1.e-12)

    # Every loose piece must occur exactly once, in an order with matching oriented endpoints.
    flat = row[offset+36:]
    records = iter(out[8])
    ids, connected = [], True
    for _ in range(int(next(records))):
        previous = None
        size = int(next(records))
        connected &= size > 0
        for _ in range(size):
            index, reverse = int(next(records)), next(records)
            ids.append(index)
            if reverse not in (0., 1.) or not 0 <= index < 6:
                raise ValueError('invalid chain member')
            a, b = flat[8*index:8*index+2], flat[8*index+6:8*index+8]
            if reverse:
                a, b = b, a
            if previous is not None:
                connected &= dist(previous, a) <= tol
            previous = b
    check('chain_partition', connected and sorted(ids) == list(range(6)) and next(records, None) is None)

    for op, dims in [(0, 3), (1, 2)]:
        observed = max(dist(x[:dims], y[:dims]) for x, y in zip(first, samples))
        check(OPS[op], bool(out[op]) and observed <= out[op][0]+1.e-12)
    for op in (2, 3, 5, 9):
        if not out[op]:
            check(OPS[op], False)
            continue
        knots, result = unpack(out[op])
        bound = out[op][-1] if op == 9 else 0. if op == 5 else tol
        values = [weighted(t) for t in grid] if op == 3 else samples
        worst = max(dist(p, result(t)) for p, t in zip(values, grid))
        check(OPS[op], 0. <= bound and worst <= bound+1.e-10 and
              dist(values[0], result(0.)) <= 1.e-12 and dist(values[-1], result(1.)) <= 1.e-12)
        if op == 9:
            check('fit_budget', bound <= budget and len(knots) == out[op][0]+degree+1)
            poles = out[op][2+len(knots):-1]
            for flag, a, b in [(1, 0, 1), (2, -2, -1)]:
                if mask & flag:
                    p, q = 4*a, 4*b
                    u = [poles[q+j]-poles[p+j] for j in range(3)]
                    v = [points[b][j]-points[a][j] for j in range(3)]
                    length = lambda x: sum(t*t for t in x)**.5
                    check('held_direction', length(u) > 0. and
                          dist([t/length(u) for t in u], [t/length(v) for t in v]) < 1.746e-6)
    if out[4]:
        count, length = map(int, out[4][:2])
        coeff = out[4][2+length:]
        check('reduced_ends', length == count+d and coeff[:2] == points[0][:2] and
              coeff[-2:] == points[-1][:2])
    for op, parts in [(6, cubics[:2]), (11, cubics)]:
        if not out[op]:
            check(OPS[op], False)
            continue
        knots, result = unpack(out[op])
        errors = []
        for j, sample in enumerate(parts):
            for t in (0., .21, .5, .87, 1.):
                x = (j+t)*knots[-1]/len(parts)
                dims = 2 if op == 11 else 3
                errors.append(dist(sample(t)[:dims], result(x)[:dims]))
        check(OPS[op], max(errors) <= tol+1.e-10)
    if out[10]:
        knots, result = unpack(out[10])
        ahead = dist(weighted(1.), cubics[0](0.)) <= tol
        extra = max(dist(result(t if ahead else 1.+t), weighted(t)) for t in grid)
        check('rational_join', extra <= tol+1.e-10)


def measure(programs, rows, rounds):
    data = encode(rows)
    order = list(programs)
    times = {name: [] for name in order}
    previous = []
    for r in range(rounds+1):
        for name in order:
            out = subprocess.check_output([programs[name], '--joint-time'], input=data)
            values = [list(map(float, line.split())) for line in out.splitlines()]
            if [v[0] for v in values] != [row[0] for row in rows]:
                raise ValueError('missing timing records')
            checks = [v[-1] for v in values]
            if not all(map(isfinite, checks)):
                raise ValueError('nonfinite timing checksum')
            if previous and compare(previous, checks)[0] != 'agree':
                raise ValueError('timed result differs')
            previous = checks
            if r:
                times[name].append([sum(v[j+1] for v in values)/len(rows)/8 for j in range(len(TIMED))])
        order.reverse()
    report = {}
    for j, op in enumerate(TIMED):
        times_ns = {k: [round(row[j], 2) for row in v] for k, v in times.items()}
        med = {k: median(v) for k, v in times_ns.items()}
        speedup = round(med['reference']/med['candidate'], 3)
        report[OPS[op]] = dict(ns=times_ns, median_ns=med, speedup=speedup)
        print(OPS[op], med, speedup)
    return dict(cases=len(rows), calls_per_round=8*len(rows), rounds=rounds, operations=report)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('reference', type=Path)
    parser.add_argument('candidate', type=Path)
    parser.add_argument('report', type=Path)
    parser.add_argument('--inputs', type=Path)
    parser.add_argument('--seed', type=int, default=SEED)
    parser.add_argument('--irregular', action='store_true', help='Vary the spacing of interior knots')
    parser.add_argument('--count', type=int, default=4096)
    parser.add_argument('--rounds', type=int, default=0)
    parser.add_argument('--timings', type=Path, help='Keep timing samples out of the reproducible report')
    args = parser.parse_args()
    if args.count < 1 or args.rounds < 0 or (args.timings and not args.rounds):
        parser.error("use a positive count and specify positive rounds for --timings")
    rows = list(cases(args.count, args.seed, args.irregular))
    data = encode(rows)
    if args.inputs:
        args.inputs.write_bytes(data)
    programs = dict(reference=args.reference, candidate=args.candidate)
    outputs = [run(exe, data, args.count) for exe in programs.values()]
    stats = {op: dict(agree=0, both_empty=0, numeric=0, refusal=0, size=0,
                      largest=0., examples=[]) for op in OPS}
    checks, failures, passed = Counter(), {}, []
    for index, (a, b) in enumerate(zip(*outputs, strict=True)):
        i, op = divmod(index, len(OPS))
        if op == 0:
            candidate, valid = [], True
        candidate.append(b)
        result, err = compare(a, b)
        r = stats[OPS[op]]
        r[result] += 1
        r['largest'] = max(err, r['largest'])
        if result not in ('agree', 'both_empty') and len(r['examples']) < 3:
            example = dict(id=i, reference=a, candidate=b)
            if op == 5 and a and b:
                example['shape'] = dict(reference=elevation_error(rows[i], a),
                                        candidate=elevation_error(rows[i], b))
            r['examples'].append(example)
        if op in TIMED and result != 'agree':
            valid = False
        if op+1 == len(OPS):
            audit(rows[i], candidate, checks, failures)
            if valid and all(not v or v[-1] != i for v in failures.values()):
                passed.append(rows[i])
    delta = sum(r['numeric']+r['refusal']+r['size'] for r in stats.values())
    report = dict(seed=args.seed, irregular=args.irregular, cases=args.count, comparisons=args.count*len(OPS),
                  differences=delta, operations=stats,
                  independent=dict(checks=checks, failures=failures))
    print(args.count*len(OPS), 'comparisons,', delta, 'differences')
    for name, r in stats.items():
        if r['examples']:
            print(name, r['numeric'], r['size'], r['refusal'])
    print(sum(checks.values()), 'checks', {k: (len(v), v[:6]) for k, v in failures.items()})
    if args.rounds and passed:
        times = measure(programs, passed, args.rounds)
        if args.timings:
            args.timings.write_text(json.dumps(dict(seed=args.seed, irregular=args.irregular, **times), indent=2, allow_nan=False)+'\n')
        else:
            report['time'] = times
    args.report.write_text(json.dumps(report, indent=2, allow_nan=False)+'\n')
    if delta or failures:
        raise SystemExit(1)


if __name__ == '__main__':
    main()
