"""Replay the eight drawing queries on shared records and inspect every returned field."""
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

XY = [0., 0., 0., 1., 0., 0., 0., 1., 0.]
PLANES = [XY, [1., -2., 3., 0., 1., 0., 0., 0., 1.],
          [0., 0., 0., 1., 0., 0., 0., .6, .8], [1., 2., 3., .8, .6, 0., -.6, .8, 0.]]
METHODS = ['classify_pieces', 'classify_pieces_within', 'split_spline_at', 'project_curve',
           'project_curve_within', 'projected_part', 'projected_edge', 'projected_edge_within']


def row(values):
    return (' '.join(map(str, values)) + '\n').encode()


def flat(values):
    return [x for group in values for x in group]


def header(mode, plane=XY, tol=1e-6, limit=64, cap=1e9, work=262144, nets=42301504):
    return [mode, *plane, tol, limit, cap, work, nets]


def knots(d, n):
    return [0] * (d+1) + list(range(1, n-d)) + [n-d] * (d+1)


def planar(d, pts, k, w):
    return [d, len(pts), *flat(pts), len(k), *k, len(w), *w]


def evaluate(d, k, poles, t):
    """Independent de Boor evaluation, used to construct picks and endpoint witnesses."""
    span = len(poles)-1 if t == k[len(poles)] else next(
        j for j in range(d, len(poles)) if k[j] <= t < k[j+1])
    active = list(poles[span-d:span+1])
    for r in range(1, d+1):
        for j in range(d, r-1, -1):
            i = span-d+j
            f = (t-k[i])/(k[i+d+1-r]-k[i])
            active[j] = [(1-f)*a+f*b for a, b in zip(active[j-1], active[j])]
    return [v/active[d][-1] for v in active[d][:-1]]


def weighted(pts, weights):
    return [[*(x*w for x in p), w] for p, w in zip(pts, weights or [1.]*len(pts))]


def drawings(rounds):
    rng = random.Random(752347)
    for i in range(rounds):
        d = 1+i%6
        n = d+1+rng.randrange(7)
        k = knots(d, n)
        scale = rng.choice([.01, 1., 1000.])
        pts = [(scale*rng.uniform(-2, 2), scale*rng.uniform(-2, 2)) for _ in range(n)]
        w = rng.choice([[], [1.]*n, [rng.choice([.25, .75, 1., 2.]) for _ in pts]])
        family = i%13
        if family == 1:
            pts = [(float(j), 2.*j+1.) for j in range(n)]
        elif family == 2:
            pts = [(2., -1.)]*n
        elif family == 3:
            d, n, k = 2, 5, [0, 0, 0, 1, 1, 2, 2, 2]
            pts, w = [(0., 0.), (1., 1.), (2., 1.), (3., 1.), (4., 0.)], []
        elif family == 4:
            d, n, k = 2, 4, [0, 0, 0, 1, 2, 2, 2]
            pts, w = [(0., 0.), (1., 2.), (3., 2.), (4., 0.)], [1.]*4
        curve = planar(d, pts, k, w)
        pieces = [[3, *curve]]
        if family == 5:
            pieces += [[1, 0., 0., 1., 2.], [2, 2., 3., 5., -.1, 1.]]
        elif family == 6:
            pieces = [[1, 1., 0., 1., 0.], [1, -2., 0., 3., 0.], [1, 3., 0., 0., 0.]]
        elif family == 7:
            pieces = [[4, 0., 0., 1., 2., 2., 2., 3., 0.]]
        elif family == 8:
            pieces = [[3, *planar(d, pts, k, [-1.]*n)], *pieces]
        elif family == 9:
            pieces = [[3, *planar(d, pts, k[:-1], w)]]
        elif family == 10:
            pieces = [[3, *planar(d, pts, k, w+[1., 1.])]]
        limit = rng.choice([d, d+1, d+2, 5, 64, 64])
        nets = rng.choice([0, n, n*max(n-d-1, 0), 20000])
        cap = 1. if family == 11 else 1e9
        for mode in [0, 1]:
            yield mode, family, header(mode, limit=limit, nets=nets, cap=cap) + [len(pieces), *flat(pieces)]
        poles = weighted(pts, w)
        picks = [pts[0], pts[-1], (90000., 0.)]
        if n>d+1:
            picks.append(evaluate(d, k, poles, k[d+1]))
        if family not in (2, 8):
            for t in [.375, .78125]:
                picks += [evaluate(d, k, poles, k[n]*t)]*2
        rng.shuffle(picks)
        tol = -1. if family == 10 else 1e-7
        yield 2, family, [*header(2, tol=tol), *curve, len(picks), *flat(picks)]

        frame = PLANES[i%4]
        xyz = [[*p, rng.uniform(-2, 2) if family%2 else 0.] for p in pts]
        h = weighted(xyz, w)
        if family == 0:
            d, n, k = 2, 3, [0, 0, 0, 1, 1, 1]
            h = weighted([(scale, 0., 0.), (scale, scale, 0.), (0., scale, 0.)],
                         [1., math.sqrt(.5), 1.])
            frame = XY
        if family == 12:
            h = weighted([[float(j), j*2., 0.] for j in range(n)], [])
            frame = XY
        interval = [0., k[n]] if i%3 else [k[n]*.125, k[n]*.875]
        ends = [evaluate(d, k, h, t) for t in interval]
        if family == 8:
            ends[0][0] += .1
        charge = 2*n*(d+1)
        work = rng.choice([0, 1, charge, charge+1, 262144]) if family in [6, 7] else 262144
        for mode in [3, 4, 5]:
            forward = mode == 5 or i%2 == 0
            yield mode, family, [*header(mode, frame, limit=limit, work=work, nets=nets, cap=cap),
                                 len(k), *k, n, *flat(h), *interval, int(forward),
                                 *flat(ends if forward else ends[::-1])]
        kind = i%3
        index = (i//3) % [14, 8, 8][kind]
        for mode in [6, 7]:
            yield mode, family, [*header(mode, frame, limit=limit, nets=nets, cap=cap),
                                 kind, index, 1., 2., -3., 2.+i%7, 1., 5.+i%5]

    # Shared-budget thresholds, including exactly one visit below the required amount.
    for n in [4096, 4097, 9500, 9501]:
        d = 2
        k = knots(d, n)
        h = [[float(i), float(i%7), float(i%11), 1.] for i in range(n)]
        for mode in (3, 4):
            for nets in (0, 6*n-1, 6*n):
                yield mode, 13, [*header(mode, nets=nets), len(k), *k, n, *flat(h),
                                 0., n-d, 1, *h[0][:3], *h[-1][:3]]


def read_net(data, start, tagged=False):
    d = int(data[start])
    j = start+1+int(tagged)
    n = int(data[j])
    j += 1
    points = list(zip(data[j:j+2*n:2], data[j+1:j+2*n:2]))
    j += 2*n
    nk = int(data[j])
    k = data[j+1:j+1+nk]
    j += 1+nk
    nw = int(data[j])
    w = data[j+1:j+1+nw]
    if (len(points) != n or n <= d or nk != n+d+1 or nw not in [0, n] or
            len(w) != nw or any(v <= 0 for v in w) or k != sorted(k) or k[d] >= k[n]):
        raise ValueError('invalid returned net')
    return (d, k, weighted(points, w)), j+1+nw


def projected_position(src, point):
    relative = [a-b for a, b in zip(point, src[1:4])]
    return [sum(a*b for a, b in zip(relative, src[p:p+3])) for p in (4, 7)]


def primitive_error(p, data, step):
    """Check both directed endpoints and distance to the bounded primitive."""
    if data[3] == 1:
        x, y, u, v = data[4:]
        dx, dy = u-x, v-y
        f = ((p[0]-x)*dx+(p[1]-y)*dy)/(dx*dx+dy*dy)
        t = step/8 if step in (0, 8) else min(max(f, 0.), 1.)
        return 'line', math.dist(p, (x+t*dx, y+t*dy))
    if data[3] != 2:
        raise ValueError('unexpected analytic output')
    x, y, radius, start, sweep = data[4:]
    def point(a):
        return x+radius*math.cos(a), y+radius*math.sin(a)
    if step in (0, 8):
        return 'arc', math.dist(p, point(start+sweep*step/8))
    angle = math.atan2(p[1]-y, p[0]-x)
    turn = (math.copysign(1., sweep)*(angle-start)) % math.tau
    if turn <= abs(sweep):
        return 'arc', abs(math.dist(p, (x, y))-radius)
    return 'arc', min(math.dist(p, point(a)) for a in (start, start+sweep))


def witness(mode, src, out, stats):
    """Check parameter coverage and positions independently of both kernels."""
    count = int(out[2])
    if count <= 0 or mode not in (2, 3, 4):
        return
    if mode == 2:
        (degree, knots_in, poles), _ = read_net(src, 15)
        low, high = knots_in[degree], knots_in[len(poles)]
        forward = True
    else:
        j = 16+src[15]
        knots_in = src[16:j]
        n = src[j]
        degree = len(knots_in)-n-1
        poles = [src[p:p+4] for p in range(j+1, j+1+4*n, 4)]
        low, high, forward = src[j+1+4*n:j+4+4*n]
        if not forward:
            low, high = -high, -low
        if out[3] != 3:
            if count != 1:
                raise ValueError('single primitive required')
            for step in range(9):
                t = low+(high-low)*step/8
                p = evaluate(degree, knots_in, poles, t if forward else -t)
                kind, err = primitive_error(projected_position(src, p), out, step)
                if not err <= src[10]:
                    raise ValueError(('primitive error', kind, err, t))
                stats[kind+'_samples'] += 1
                stats[kind+'_max_error'] = max(stats[kind+'_max_error'], err)
            return
    j = 3
    last = low
    for _ in range(count):
        if out[j] != 3 or out[j+2] != 0:
            raise ValueError('explicit spline required')
        (d, k, h), j = read_net(out, j+1, tagged=True)
        begin, end = k[d], k[len(h)]
        if d != degree or begin != last:
            raise ValueError(('wrong interval', begin, last, degree, d))
        for t in [begin, (begin+end)*.5, end]:
            ref = evaluate(degree, knots_in, poles, t if forward else -t)
            if mode != 2:
                ref = projected_position(src, ref)
            err = math.dist(ref, evaluate(d, k, h, t))
            if not err <= 1e-9:
                raise ValueError(('position error', err, t))
            key = 'split' if mode == 2 else 'projection'
            stats[key+'_samples'] += 1
            stats[key+'_max_error'] = max(stats[key+'_max_error'], err)
        last = end
    if last != high or j != len(out):
        raise ValueError(('incomplete curve', last, high, j, len(out)))


def run(exe, data, flag=None):
    p = subprocess.run([exe, *([flag] if flag else [])], input=data, capture_output=True)
    if p.returncode:
        raise RuntimeError((exe, p.returncode, p.stderr.decode()[-2000:]))
    return p.stdout, int(p.stderr.strip()) if flag == '--timing' else None


def inputs(batch, args):
    native = b''.join(row(x) for _, _, x in batch)
    edges = b''.join(row(x) for mode, _, x in batch if mode >= 6)
    records = run(args.native, edges, '--export')[0]
    for exe in args.replay:
        if records != run(exe, edges, '--export')[0]:
            raise ValueError(('edge export differs', exe))
    it = iter(records.splitlines())
    rust = b''.join(row(x[:15]).rstrip()+b' '+next(it)+b'\n' if m >= 6 else row(x)
                    for m, _, x in batch)
    if next(it, None) is not None:
        raise ValueError('extra edge record')
    return native, rust


def compare(batch, args, start, digest, counts, stats):
    a, b = inputs(batch, args)
    original = run(args.rust, b)[0]
    native = run(args.native, a)[0]
    for exe in args.replay:
        if run(exe, a)[0] != native:
            raise ValueError(('replay differs', exe, start))
    for name, data in zip(digest, (a, b, original)):
        digest[name].update(data)
    actual, expected = native.splitlines(), original.splitlines()
    if len(actual) != len(batch) or len(expected) != len(batch):
        raise ValueError(('record count', len(batch), len(actual), len(expected)))
    for index, ((m, family, x), left, right) in enumerate(zip(batch, actual, expected), start):
        u = list(map(float, left.split()))
        v = list(map(float, right.split()))
        if struct.pack(f'<{len(u)}d', *u) != struct.pack(f'<{len(v)}d', *v):
            j = next((j for j, (a, b) in enumerate(zip(u, v))
                      if struct.pack('d', a) != struct.pack('d', b)), min(len(u), len(v)))
            raise ValueError((index, METHODS[m], family, j, u[j:j+2], v[j:j+2]))
        if not all(map(math.isfinite, u)):
            raise ValueError(('nonfinite', index))
        stats['fields'] += len(u)
        counts[METHODS[m]]['images' if u[2] > 0 else 'empty' if u[2] == 0 else 'refused'] += 1
        try:
            witness(m, x, u, stats)
        except ValueError as error:
            raise ValueError((index, METHODS[m], family, error)) from error


def benchmark(args, batch):
    a, b = inputs(batch, args)
    pairs = [(args.native, a), (args.rust, b)]
    expected = [run(exe, data)[0] for exe, data in pairs]
    samples = [[], []]
    for turn in range(5):
        for i in (turn % 2, 1-turn % 2):
            out, ns = run(*pairs[i], '--timing')
            if out != expected[i]:
                raise ValueError(('timing changed results', pairs[i][0]))
            samples[i].append(ns)
    return dict(queries=len(batch), native_ns=samples[0], rust_ns=samples[1],
                rust_over_native=statistics.median(samples[1])/statistics.median(samples[0]))


def save(path, data):
    path.write_text(json.dumps(data, ensure_ascii=False, indent=2, sort_keys=True)+'\n')


def main():
    from itertools import islice
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ['native', 'rust', 'out']:
        parser.add_argument('--'+name, type=Path, required=True)
    parser.add_argument('--replay', type=Path, action='append', default=[])
    parser.add_argument('--timings', type=Path)
    parser.add_argument('--rounds', type=int, default=12500)
    args = parser.parse_args()
    if args.rounds <= 0:
        parser.error('positive round count required')
    counts = {name: Counter() for name in METHODS}
    digest = {name: hashlib.sha256() for name in ['inputs', 'reference_inputs', 'expected']}
    stats = Counter()
    start = 0
    stream = drawings(args.rounds)
    while batch := list(islice(stream, 4096)):
        compare(batch, args, start, digest, counts, stats)
        start += len(batch)
    result = dict(rounds=args.rounds, queries=start, methods=counts, checks=stats,
                  replays=[p.name for p in args.replay], differing=0,
                  sha256={k: h.hexdigest() for k, h in digest.items()})
    save(args.out, result)
    print(start, stats, flush=True)
    if args.timings:
        batch = list(islice(drawings(args.rounds), min(2048, args.rounds*8)))
        timed = benchmark(args, batch)
        timed['methods'] = {
            name: benchmark(args, [case for case in batch if case[0] == mode])
            for mode, name in enumerate(METHODS)
        }
        save(args.timings, timed)
        print(timed["rust_over_native"])


if __name__ == '__main__':
    main()
