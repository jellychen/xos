"""Verify regularized solid booleans against independent section integrals and SolidCore."""

import argparse
from collections import Counter
import json
import math
from pathlib import Path
import random
import statistics
import subprocess


FAMILIES = ('corner', 'flush', 'through', 'slot', 'blind', 'touch', 'apart', 'equal',
            'rotated', 'tilted', 'bore', 'boss', 'taper', 'plugs', 'turned', 'step', 'skew', 'comb')
OPS = ('union', 'cut', 'intersect')


def sample(rng, name):
    """Build independently parameterized operands from dimensions rather than reference output."""
    u = rng.uniform
    a = [u(5., 12.) for _ in range(3)]
    b = [d*u(.45, .85) for d in a]
    p = [d-.45*r for d, r in zip(a, b)]
    kind, c, s = 0, 1., 0.
    if name == 'flush':
        p[1:] = [0., 0.]
        b[1:] = a[1:]
    if name == 'equal':
        b, p = a[:], [0.]*3
    if name in ('touch', 'apart'):
        p[0] = a[0] + (0 if name == 'touch' else u(.1, 4.))
    if name in ('through', 'blind', 'slot'):
        p = [(d-r)*u(.2, .8) for d, r in zip(a, b)]
        p[2], b[2] = -1., a[2]+2.
        if name == 'slot':
            p[1], b[1] = -1., a[1]+2.
        if name == 'blind':
            p[2] = u(.2, .75)*a[2]
    if name in ('rotated', 'tilted'):
        # A slanted channel crossing two opposite walls. Both rails stay strictly
        # between the side faces. The second extrusion extends beyond both caps.
        kind = 4 if name == 'rotated' else 5
        j = kind-3
        k = 3-j
        angle = rng.choice((-1., 1.))*u(.05, .48)*min(1., a[0]/a[j])
        c, s = math.cos(angle), math.sin(angle)
        b[0], b[j], b[k] = .24*a[0], 3*max(a), a[k]+2
        p[0] = (a[0]-b[0]*c+b[j]*s)/2
        p[j] = (a[j]-b[0]*s-b[j]*c)/2
        p[k] = -1.
    if name in ('bore', 'boss', 'taper', 'plugs', 'turned', 'step'):
        kind = 3 if name == 'plugs' else 1
        r = min(a[:2])*u(.08, .23)
        p = [a[0]*u(.33,.67), a[1]*u(.33,.67), -u(.3, 1.5)]
        if name in ('boss', 'step'):
            p[2] = a[2]*u(.25,.8)
        if name in ('turned', 'step'):
            kind, p[0], p[1] = 2, 0., 0.
        b = [r, r*u(.5,.85) if name == 'taper' else r, a[2]+3.]
    if name == 'skew':
        kind = 6
        angle = rng.choice((-1., 1.))*u(.04, .34)*min(1., a[0]/(a[1]+a[2]))
        c, s = math.cos(angle), math.sin(angle)
        b = [.23*a[0], 3*max(a), 3*max(a)]
        axes = ((c*c,c*s,s), (-s,c,0.), (-c*s,-s*s,c))
        p = [(a[i]-sum(d*v[i] for d, v in zip(b, axes)))/2 for i in range(3)]
    if name == 'comb':
        kind, c = 7, rng.randint(2, 12)
        p = [-1., a[1]*u(.41,.57), 0.]
        b = [a[0]+2., a[1]*u(.1,.26), a[2]]
    return kind, a, p, b, c, s


def row(index, data, op):
    kind, a, p, b, c, s = data
    return ' '.join(map(str, (index, kind, op, *a, *p, *b, c, s)))+'\n'


def boxes(data, name):
    """Area, volume and first moments using interval overlap and slanted rail lengths."""
    kind, a, p, b, c, s = data
    va, vb = math.prod(a), math.prod(b)
    sa = sum(2*va/d for d in a)
    sb = sum(2*vb/d for d in b)
    ca = [d/2 for d in a]
    cb = [x+d/2 for x, d in zip(p, b)]
    if kind == 7:
        n, width = c, a[0]/(2*c-1)
        x, y, h = a
        base = y/3
        strip = n*width
        va = h*(x*base+strip*(y-base))
        sa = 2*va/h + 2*h*(x+base+n*(y-base))
        ca[1] = h*(x*base**2+strip*(y**2-base**2))/(2*va)
        vi = strip*b[1]*h
        si = 2*vi/h + 2*h*(strip+n*b[1])
        ci = cb
        areas = (sa+sb-si, sa-2*vi/h+2*h*(strip-n*b[1]), si)
        return combine(areas, (1, n+1, n), va, vb, vi, ca, cb, ci)
    if kind == 6:
        cb = ci = ca
        vi = a[1]*a[2]*b[0]/(c*c)
        cut_a = 2*(a[1]+a[2])*b[0]/(c*c)
        cut_b = 2*a[1]*a[2]/(c*c)
        si, contact = cut_a+cut_b, 0.
    elif kind >= 4:
        j, k = kind-3, 6-kind
        cb[0], cb[j] = ca[0], ca[j]
        # Changing variables from the transverse coordinate to x scales
        # the channel width by 1/c and each slanted rail length by 1/c.
        vi = a[k]*a[j]*b[0]/c
        ci = ca
        cut_a = 2*(a[j]+a[k])*b[0]/c
        cut_b = 2*a[j]*a[k]/c
        si = cut_a+cut_b
        contact = 0.
    else:
        ends = [x+d for x, d in zip(p, b)]
        low = [max(0., x) for x in p]
        high = [min(x, y) for x, y in zip(a, ends)]
        spans = [max(0., h-l) for l, h in zip(low, high)]
        vi = math.prod(spans)
        ci = [(l+h)/2 for l, h in zip(low, high)]
        si = cut_a = cut_b = contact = 0.
        for i in range(3):
            cross = spans[i-1]*spans[i-2]
            if vi:
                si += 2*cross
                cut_a += cross*((p[i] <= 0.)+(ends[i] >= a[i]))
                cut_b += cross*((p[i] > 0.)+(ends[i] < a[i]))
            elif p[i] == a[i]:
                contact += cross
    areas = (sa+sb-si-2*contact, sa-cut_a+cut_b, si)
    pieces = (2 if name == 'apart' else 1, 2 if name in ('slot','rotated','tilted','skew') else 1, 1)
    return combine(areas, pieces, va, vb, vi, ca, cb, ci)


def round_tools(data, name):
    """Integrate an axial frustum in closed form, including its slant height and first moment."""
    kind, a, p, b, _, _ = data
    pi = math.pi
    va = pi*a[0]**2*a[2] if kind == 2 else math.prod(a)
    sa = 2*pi*a[0]*(a[0]+a[2]) if kind == 2 else sum(2*va/d for d in a)
    ca = [0., 0., a[2]/2] if kind == 2 else [d/2 for d in a]

    def section(z, height):
        r = b[0]+(b[1]-b[0])*(z-p[2])/b[2]
        t = r+(b[1]-b[0])*height/b[2]
        den = r*r+r*t+t*t
        volume = pi*height*den/3
        center = z+height*(r*r+2*r*t+3*t*t)/(4*den)
        wall = pi*(r+t)*math.hypot(height, r-t)
        return volume, [p[0], p[1], center], wall, pi*r*r, pi*t*t

    vb, cb, wb, base, end = section(p[2], b[2])
    sb = wb+base+end
    z = max(0., p[2])
    vi, ci, wi, lo, hi = section(z, a[2]-z)
    si = wi+lo+hi
    removed = hi+(lo if z == 0. else 0.)
    areas = (sa+sb-si, sa-removed+si-removed, si)
    if kind == 3:
        return combine((sa+sb-si, sb-si+2*removed, si), (1, 2, 1), vb, va, vi, cb, ca, ci)
    return combine(areas, (1, 1, 1), va, vb, vi, ca, cb, ci)


def combine(areas, pieces, va, vb, vi, ca, cb, ci):
    for op, (volume, signs) in enumerate(((va+vb-vi, (1,1,-1)), (va-vi,(1,0,-1)), (vi,(0,0,1)))):
        if volume == 0:
            yield (0, ())
        else:
            center = [sum(k*v*x for k, v, x in zip(signs, (va, vb, vi), coords))/volume
                      for coords in zip(ca, cb, ci)]
            yield pieces[op], (areas[op], volume, *center)


def cases(count, names):
    rng = random.Random(704325)
    for i in range(count):
        name = names[i % len(names)]
        data = sample(rng, name)
        truth = (boxes if data[0] in (0,4,5,6,7) else round_tools)(data, name)
        for op, expected in enumerate(truth):
            yield name, op, data, expected


def execute(program, stream, closed):
    mode = '--boolean-closed' if closed else '--boolean-trial'
    run = subprocess.run([program, mode], input=stream, text=True,
                         capture_output=True, timeout=240)
    lines = run.stdout.splitlines()
    if run.returncode or len(lines) != stream.count('\n'):
        raise RuntimeError((program, len(lines), run.stderr[-1200:]))
    if lines[0].split()[1:] != lines[1].split()[1:]:
        raise RuntimeError('warm-up repeat changed the result')
    timing = next(s for s in run.stderr.splitlines() if s.startswith('boolean_ns '))
    return lines[1:], int(timing.split()[1])/1e6


def error(actual, expected):
    return (abs(actual[0]/expected[0]-1), abs(actual[1]/expected[1]-1),
            max(abs(x-y) for x, y in zip(actual[2:], expected[2:])))


def compare(args):
    binaries = {'cpp': args.local}
    if args.reference != '-':
        binaries['rust'] = args.reference
    peak = {k: [0.]*3 for k in binaries}
    if 'rust' in binaries:
        peak['pair'] = [0.]*3
    measured = {k: [0.]*args.runs for k in binaries}
    kinds = Counter()
    empty = 0
    differences = Counter()
    failures = Counter()
    witnesses = []
    names = (args.family,) if args.family else FAMILIES
    inputs = cases(args.count, names)
    for begin in range(0, args.count, 128):
        rows = [next(inputs) for _ in range(3*min(128, args.count-begin))]
        stream = ''.join(row(i, d, op) for i, (_, op, d, _) in enumerate([rows[0], *rows]))
        outputs = {}
        for iteration in range(args.runs):
            for key in list(binaries)[::(-1)**iteration]:
                lines, ms = execute(binaries[key], stream, key == 'rust' and args.closed)
                if lines != outputs.setdefault(key, lines):
                    raise RuntimeError((key, 'unstable', begin))
                measured[key][iteration] += ms
        for i, (name, op, data, (count, exact)) in enumerate(rows):
            kinds[name] += 1
            empty += count == 0
            topology, values = {}, {}
            for key, lines in outputs.items():
                cols = lines[i].split()
                if int(cols[0]) != i+1:
                    raise RuntimeError((key, 'wrong row', i))
                if count == 0 and cols[1:] == ['empty']:
                    continue
                reason = None
                if len(cols) != 10:
                    reason = cols[1]
                elif int(cols[1]) != count or not count:
                    reason = 'component_count'
                else:
                    topology[key] = cols[2:5]
                    values[key] = list(map(float, cols[5:]))
                    errors = error(values[key], exact)
                    if not all(e < 1e-8 for e in errors):
                        reason = 'measure'
                    else:
                        peak[key] = list(map(max, errors, peak[key]))
                if reason:
                    failures[f'{key}/{name}/{OPS[op]}/{reason}'] += 1
                    if len(witnesses) < 10:
                        witnesses.append([begin+i//3, key, row(1,data,op).strip(), lines[i], exact])
            if 'rust' in values and 'cpp' in values:
                if topology['rust'] != topology['cpp']:
                    differences[name] += 1
                pair = error(values['cpp'], values['rust'])
                if not all(e < 1e-8 for e in pair):
                    failures[f'pair/{name}/{OPS[op]}/measure'] += 1
                peak['pair'] = list(map(max, pair, peak['pair']))
    report = {'seed': 704325, 'pairs': args.count, 'operations': 3*args.count,
              'operations_by_family': kinds, 'expected_empty': empty,
              'metrics': ['relative_area', 'relative_volume', 'absolute_centroid'],
              'maximum_error': peak, 'failures': failures, 'witnesses': witnesses}
    if 'rust' in binaries:
        report['rust_contract'] = 'Closed' if args.closed else 'Proved'
        report['topology_count_differences'] = differences
    if args.runs > 1 and not failures and not differences and 'rust' in binaries:
        report['boolean_ms'] = measured
        report['ratio'] = statistics.median(measured['rust'])/statistics.median(measured['cpp'])
    return report


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('reference', help='Rust executable or - for independent stress')
    parser.add_argument('local')
    parser.add_argument('output', type=Path)
    parser.add_argument('--count', type=int, default=1024, help='Model pairs, three operations each')
    parser.add_argument('--runs', type=int, default=1)
    parser.add_argument('--closed', action='store_true', help='Use the default SolidCore contract')
    parser.add_argument('--family', choices=FAMILIES)
    args = parser.parse_args()
    if args.closed and args.reference == '-':
        parser.error('--closed requires a SolidCore executable')
    if args.count < 1 or args.runs < 1:
        parser.error('positive counts required')
    report = compare(args)
    payload = json.dumps(report, indent=2, allow_nan=False)
    args.output.write_text(payload+'\n')
    print(payload)
    if report['failures']:
        raise SystemExit(1)


if __name__ == '__main__':
    main()
