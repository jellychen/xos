"""Compare full-domain rational edge certificates, including exact work debits and output bits."""

import argparse
from bisect import bisect_right
from collections import Counter
from dataclasses import dataclass, replace
import json
from math import dist, isfinite, nextafter, ulp
from pathlib import Path
import random
from statistics import median
import struct
import subprocess

from joints import evaluator, halves

SEED = 318761
LIMIT = 2_000_000_000
STATUS = ('certified', 'unresolved', 'invalid', 'too_large')


@dataclass
class Piece:
    a: float
    b: float
    degree: int
    knots: list
    poles: list

    def fields(self):
        yield from (self.a, self.b, self.degree, len(self.knots), len(self.poles))
        yield from self.knots
        for p in self.poles:
            yield from p


@dataclass
class Case:
    index: int
    native: int
    mask: int
    tolerance: float
    budget: int
    first: list
    second: list
    family: str

    def encode(self):
        row = [self.index, self.native, self.mask, self.tolerance, self.budget, len(self.first), len(self.second)]
        for piece in self.first+self.second:
            row.extend(piece.fields())
        return (' '.join(map(str, row))+'\n').encode()


def clamped(d):
    return [0.]*(d+1)+[1.]*(d+1)


def bezier(a, b, poles):
    d = len(poles)-1
    return Piece(a, b, d, clamped(d), poles)


def refine(piece):
    """Insert one missing knot at a time with the textbook homogeneous recurrence."""
    k, p, d = piece.knots[:], piece.poles[:], piece.degree
    for x in sorted(set(k)-{0., 1.}):
        while k.count(x) < d:
            i = bisect_right(k, x)
            row = p[:i-d]
            for j in range(i-d, i-k.count(x)):
                t = (x-k[j])/(k[j+d]-k[j])
                row.append([(1.-t)*a+t*b for a, b in zip(p[j-1], p[j])])
            p = row+p[i-k.count(x)-1:]
            k.insert(i, x)
    return Piece(0., 1., d, k, p)


def unpack(piece):
    k, p, d = piece.knots, piece.poles, piece.degree
    return [bezier(k[i+d], k[i+d+1], p[i:i+d+1]) for i in range(0, len(p)-1, d)]


def reverse(pieces):
    return [Piece(1.-p.b, 1.-p.a, p.degree, [1.-x for x in reversed(p.knots)], p.poles[::-1])
            for p in reversed(pieces)]


def shifted(pieces, offset):
    return [replace(p, poles=[[x, y, z+w*offset, w] for x, y, z, w in p.poles]) for p in pieces]


def generate(rng, i):
    native = i % 2
    family = (i//2) % 12
    mask = (i//24) % 4
    d = rng.choice((1, 2, 2, 3, 3, 4, 5, 6, 7, 8))
    if i % 29 == 0:
        d = rng.randint(9, 16)
    size = rng.randint(1, 5)
    breaks = sorted(x/1024. for x in rng.sample(range(1, 1024), size-1))
    if family == 6:
        breaks = [2.**-rng.randint(20, 43), .5, 1.-2.**-28]
    knots = [0.]*(d+1)+[x for x in breaks for _ in range(rng.randint(1, d))]+[1.]*(d+1)
    points = []
    scale = rng.choice((.01, 1., 50.))
    for j in range(len(knots)-d-1):
        w = rng.uniform(.25, 4.) if family != 5 else 1.
        points.append([j*.125*w, rng.uniform(-scale, scale)*w, rng.uniform(-scale, scale)*w, w])
    source = Piece(0., 1., d, knots, points)
    packed = refine(source)
    parts = unpack(packed)
    first = [packed] if i % 3 == 0 else parts
    second = [source] if native else [packed]
    tol, budget = 1.e-6, LIMIT
    label = ['exact', 'mismatched_breaks', 'displaced', 'separated', 'interior', 'polynomial',
             'narrow', 'invalid', 'work', 'opposed', 'rescaled', 'mixed_degree'][family]
    if family == 1:
        first = []
        for p in parts:
            m = (p.a+p.b)*.5
            l, r = halves(p.poles)
            first.extend((bezier(p.a, m, l), bezier(m, p.b, r)))
    if family in (2, 3):
        second = shifted(second, tol*(.7 if family == 2 else 2.))
    if family == 4:
        x = rng.uniform(-1., 1.)
        first = [bezier(0., 1., [[0., x, 0., 1.], [2., x, 0., 1.]])]
        off = rng.uniform(.0001, .5)
        second = [bezier(0., 1., [[0., x, 0., 1.], [1., x, off, 1.], [2., x, 0., 1.]])]
        tol = off*rng.choice((.499, .501, .55))
    if family == 7:
        damage = (i//96) % 10
        p = first[0]
        if damage == 0:
            first = []
        elif damage == 1:
            first = [replace(p, degree=0)]
        elif damage == 2:
            second = [replace(second[0], knots=second[0].knots[:-1])]
        elif damage == 3:
            first = [replace(p, a=.01)]
        elif damage == 4:
            first = [replace(p, poles=[[*p.poles[0][:3], -1.]]+p.poles[1:])]
        elif damage == 5:
            tol = 0.
        elif damage == 6:
            tol = 1.01
        elif damage == 7:
            second = [replace(second[0], knots=[-.25]+second[0].knots[1:])]
        elif damage == 8:
            first = [p, p]
        else:
            first = [replace(p, degree=17)]
    if family == 8:
        budget = rng.choice([0, 1, 12, 100, 600, 999, 1500, 3500, 7777])
    if family == 9:
        second = reverse(second)
    if family == 10:
        factor = 2.**rng.randint(-20, 20)
        second = [replace(p, poles=[[v*factor for v in h] for h in p.poles]) for p in second]
    if family == 11:
        def line(n):
            return bezier(0., 1., [[j/n, (j/n)*scale, 0., 1.] for j in range(n+1)])
        first, second = [line(d)], [line(rng.randint(1, 16))]
    if mask & 1:
        first = reverse(first)
    if mask & 2:
        second = reverse(second)
    rng.shuffle(first)
    return Case(i, native, mask, tol, budget, first, second, label)


def decode(bits):
    return struct.unpack('>d', struct.pack('>Q', bits))[0]


def run(program, rows, timed=False):
    data = b''.join(r.encode() for r in rows)
    raw = subprocess.check_output([program, '--rim-time' if timed else '--rim-trial'], input=data)
    result = []
    for row, line in zip(rows, raw.splitlines(), strict=True):
        i, code, bits, work, ns = map(int, line.split())
        if i != row.index or code not in range(4) or not 0 <= work <= row.budget or (code and bits):
            raise ValueError((row.index, line))
        if not code and not 0. <= decode(bits) <= row.tolerance:
            raise ValueError(('invalid bound', row.index))
        result.append((code, bits, work, ns))
    return result


def check_shape(case, bits):
    """Validate every returned bound on each nonempty common span, including both ends."""
    def boundary(pieces, backwards):
        curves = sorted(pieces, key=lambda p: p.a)
        if backwards:
            curves = reverse(curves)
        cuts, methods = set(), []
        for p in curves:
            cuts.update(p.a+(p.b-p.a)*u for u in p.knots)
            methods.append((p.a, p.b, evaluator(p.knots, p.poles)))
        return cuts, methods

    x, left = boundary(case.first, case.mask & 1)
    y, right = boundary(case.second, case.mask & 2)
    breaks = sorted(x | y)
    count = 0
    for a, b in zip(breaks, breaks[1:]):
        def local(methods):
            lo, hi, sample = next(m for m in methods if m[0] <= a and b <= m[1])
            return lambda t: sample((t-lo)/(hi-lo))
        p, q = local(left), local(right)
        for i in range(9):
            t = a+(b-a)*(i/8.)
            l, r = p(t), q(t)
            error = dist(l, r)
            if not isfinite(error) or error > decode(bits)+256*ulp(max(1., *map(abs, l+r))):
                raise ValueError(('optimistic certificate', case.index, error, decode(bits)))
            count += 1
    return count



def measure(programs, rows, rounds):
    result = {}
    for native in (0, 1):
        subset = [p for p in rows if p.native == native]
        samples = {key: [] for key in programs}
        expect = None
        for r in range(rounds+1):
            for name in list(programs)[::1 if r % 2 == 0 else -1]:
                values = run(programs[name], subset, True)
                check = [v[:3] for v in values]
                if expect is not None and check != expect:
                    raise ValueError('timed proof diverged')
                expect = check
                if r:
                    samples[name].append(round(sum(v[3] for v in values)/len(values)/8, 2))
        med = {key: median(ns) for key, ns in samples.items()}
        label = 'native' if native else 'fitted'
        result[label] = dict(cases=len(subset), calls=8*len(subset), rounds=rounds, ns=samples,
                             median_ns=med, speedup=round(med['reference']/med['candidate'], 3))
        print(label, med, result[label]['speedup'])
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('reference', type=Path)
    parser.add_argument('candidate', type=Path)
    parser.add_argument('report', type=Path)
    parser.add_argument('--inputs', type=Path)
    parser.add_argument('--count', type=int, default=4096)
    parser.add_argument('--rounds', type=int, default=0)
    parser.add_argument('--timings', type=Path)
    args = parser.parse_args()
    if args.count <= 0 or args.rounds < 0 or bool(args.rounds) != bool(args.timings):
        parser.error('use a positive --count and give both --rounds and --timings for measurements')
    rng = random.Random(SEED)
    programs = dict(reference=args.reference, candidate=args.candidate)
    passed, errors = [], []
    counts, mismatch = {}, Counter()
    checks = total = 0
    if args.inputs:
        args.inputs.write_bytes(b'')
    for start in range(0, args.count, 256):
        cases = [generate(rng, i) for i in range(start, min(start+256, args.count))]
        expected = run(args.reference, cases)
        limits = []
        for case, (code, bits, work, _) in zip(cases, expected):
            if code == 0 and case.index % 7 == 0:
                cost = case.budget-work
                for i in (cost-1, cost):
                    limits.append(replace(case, index=args.count+2*case.index+i-cost+1, budget=i,
                                          family='budget_limit'))
                limits.append(replace(case, index=3*args.count+case.index,
                                      tolerance=nextafter(decode(bits), 0.), family='gap_limit'))
        if limits:
            expected.extend(run(args.reference, limits))
            cases.extend(limits)
        if args.inputs:
            with args.inputs.open('ab') as out:
                out.writelines(p.encode() for p in cases)
        actual = run(args.candidate, cases)
        for item, a, b in zip(cases, expected, actual, strict=True):
            total += 1
            kind = 'native' if item.native else 'fitted'
            key = kind+'/'+item.family
            counts.setdefault(key, Counter())[STATUS[b[0]]] += 1
            if a != b:
                mismatch.update(name for name, x, y in zip(('status', 'bits', 'work'), a, b) if x != y)
                if len(errors) < 12:
                    errors.append(dict(id=item.index, family=key, reference=a, candidate=b))
            if b[0] == 0:
                checks += check_shape(item, b[1])
                if a == b and item.index < min(2048, args.count):
                    passed.append(item)
            if item.family == 'budget_limit':
                required = 0 if (item.index-args.count) % 2 else 3
                if b[0] != required or (not required and b[2]):
                    raise ValueError(('wrong budget boundary', item.index))
            if item.family == 'invalid' and b[0] != 2:
                raise ValueError(('malformed input accepted', item.index))
            if item.family == 'separated' and b[0] == 0:
                raise ValueError(('separated rims accepted', item.index))
    result = dict(seed=SEED, cases=args.count, comparisons=total, sampled_pairs=checks,
                  grouped=counts, mismatches=mismatch, differences=errors)
    print(total, 'comparisons', checks, 'sample pairs', dict(mismatch), errors[:2])
    args.report.write_text(json.dumps(result, indent=2, sort_keys=True)+'\n')
    if errors:
        raise SystemExit(1)
    if args.timings:
        elapsed = measure(programs, passed, args.rounds)
        args.timings.write_text(json.dumps(elapsed, indent=2)+'\n')


if __name__ == '__main__':
    main()
