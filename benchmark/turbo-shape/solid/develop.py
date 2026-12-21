"""Cross-check sheet developments, spline derivative bounds and section frames."""

import argparse
from collections import Counter, defaultdict
from itertools import islice
import json
from math import comb, cos, dist, fsum, hypot, isfinite, pi, sin, tan, ulp
from pathlib import Path
from random import Random
from statistics import median
from struct import iter_unpack
import subprocess
from tempfile import TemporaryDirectory


SEED = 593501
X, Y = (1., 0., 0.), (0., 1., 0.)
NAMES = [('chart_point', 'chart_param', 'chart_jacobian'),
         ('hermite_fourth', 'hermite_remainder', 'hermite_cubic', 'hermite_nodes'),
         ('smooth_pieces', 'smooth_span', 'smooth_rates', 'smooth_slack', 'smooth_at'),
         ('flatten_curves',),
         ('zone_tolerance_for_size', 'point_frames', 'open_section_turns'),
         ('surface_eval', 'surface_derivs', 'surface_project', 'surface_net')]


def flat(values):
    for value in values:
        if isinstance(value, (tuple, list)):
            yield from flat(value)
        else:
            yield value


def chart_point(chart, uv):
    form, radius, angle, depth, _, x, y = chart
    u, v = uv
    if form == 0:
        return x[0]*u + y[0]*v, y[1]*v
    if form == 1:
        return (radius+depth)*u, v
    rho = (radius + v*tan(angle) + depth*cos(angle))/abs(sin(angle))
    phi = -u*sin(angle)
    return rho*cos(phi), rho*sin(phi)


def curve(rng, degree, extra, rational, planar):
    knots = [0.]*(degree+1) + [i/(extra+1) for i in range(1, extra+1)] + [1.]*(degree+1)
    if extra >= 2 and degree >= 2:
        knots[degree+2] = knots[degree+1]
    points = []
    for i in range(degree+1+extra):
        weight = rng.uniform(.76, 1.32) if rational else 1.
        coords = [3.*i/(degree+extra), rng.uniform(-1., 1.)]
        if not planar:
            coords.append(rng.uniform(-5., 5.))
        points.append([v*weight for v in coords] + [weight])
    return len(knots), knots, len(points), points


def cases(count):
    rng = Random(SEED)
    def xyz():
        return tuple(rng.uniform(-5., 5.) for _ in range(3))
    for i in range(count):
        k, kind = divmod(i, 5)
        mode = k % 20
        if kind in (0, 3):
            form = [0, 1, 2, 2][k % 4] if kind == 0 else (0 if mode < 2 else 1 if mode < 4 else 2)
            radius = rng.uniform(4., 10.)
            angle = rng.uniform(.07, 1.12)*rng.choice([-1, 1])
            depth = rng.uniform(-.5, .5)
            x, y = X, Y
            if form == 0:
                x, y = (rng.uniform(.2, 4.), 0., 0.), (rng.uniform(-2., 2.), rng.uniform(.1, 3.), 0.)
            if kind == 0:
                u, v = rng.uniform(-90., 90.), rng.uniform(-1., 1.)
                chart = (form, radius, angle, depth, xyz(), x, y)
                p = chart_point(chart, (u, v))
                if mode == 12:
                    y = x
                elif mode == 13:
                    depth = -radius
                elif mode == 14:
                    angle = 0.
                elif mode == 15:
                    v = -2.*radius/tan(angle)
                elif mode == 18:
                    p = (0., 0.)
                elif mode == 19:
                    x = (2., 0., 0.)
                args = ((form, radius, angle, depth, chart[4], x, y), (u, v), p, u)
            else:
                chart = (form, radius, angle, depth, xyz(), x, y)
                target = 10.**rng.uniform(-4., -1.)
                if mode in (0, 2, 4, 5, 6, 7, 18, 19):
                    a, b = [rng.uniform(-4., 4.), .1, 1.], [rng.uniform(-5., 5.), .9, 1.]
                    if mode == 4:
                        b[0] = a[0]
                    elif mode == 5:
                        b[1] = a[1]
                    elif mode == 18:
                        b[1] = -2.*radius/tan(angle)
                    elif mode == 19:
                        target = 1.e-20
                    spline = 4, [0., 0., 1., 1.], 2, [a, b]
                else:
                    spline = curve(rng, 2 + k % 4, 2 if mode in (3, 12, 13, 14) else 0,
                                   mode % 3 != 0, True)
                args = chart, target, spline
        elif kind == 1:
            c = [rng.uniform(.1, 2.) for _ in range(4)]
            g = [rng.uniform(.1, 2.) for _ in range(4)]
            a, b = rng.uniform(-1., 0.), rng.uniform(0., 1.)
            args = c, g, a, b, 10.**rng.uniform(-5., 0.), [rng.uniform(-3., 3.) for _ in range(8)]
        elif kind == 2:
            form = min(4, mode % 8)
            span = (-.2, 2.3)
            if form == 0:
                shape = xyz(), xyz()
            elif form <= 2:
                shape = xyz(), X, Y, rng.uniform(.2, 5.), rng.uniform(.2, 5.)
            elif form == 3:
                n = rng.randint(2, 10)
                span = (.15, n-.5 if mode == 11 else n-1.25)
                shape = n, [xyz() for _ in range(n)]
            else:
                degree = 1 + (k//4) % 6
                span = (.125, .93) if mode % 2 else (0., 1.)
                shape = curve(rng, degree, rng.randint(0, 4), mode % 3 != 0, False)
            args = form, span, shape
        else:
            sizes = [0., .00005, .005, .5, 500., 50000., 5.e6, 9876543.21]
            size = sizes[mode] if mode < len(sizes) else 10.**rng.uniform(-10., 12.)
            points = [xyz() for _ in range(rng.randint(2, 13))]
            if mode in (0, 1):
                points = [points[0]]*3 if mode == 0 else []
            elif mode == 2:
                points[1] = points[0]
            stations = [0, 1, 258, 2, 3, 257][mode-3] if 3 <= mode <= 8 else rng.randint(2, 10)
            ends = [(xyz(), xyz()) for _ in range(k % 6)]
            if mode in (9, 10, 11):
                ends.append(((0., 0., 0.), (1.e-5*[.99, 1., 1.01][mode-9], 0., 0.)))
            args = size, stations, xyz(), len(points), points, len(ends), ends
        line = ' '.join(map(str, flat([i, kind, args]))) + '\n'
        yield i, kind, args, line.encode()


def probes(count):
    rng = Random(SEED+1)
    for i in range(count):
        form = i % 6
        origin = tuple(rng.uniform(-15.,15.) for _ in range(3))
        radius, other, height = rng.uniform(2.,6.), rng.uniform(.2,1.8), rng.uniform(2.,5.)
        u, v = rng.uniform(.01,6.2), rng.uniform(.01,.99)
        x, y = X, Y
        net = []
        if form == 0:
            x, y = (1.5,0.,0.), (.25,1.75,0.)
            offset = (1.5*u+.25*v,1.75*v,0.)
        elif form == 5:
            u = rng.uniform(.01,.99)
            m, n = rng.randint(2,5), rng.randint(2,4)
            ku, kv = [0.]*m+[1.]*m, [0.]*n+[1.]*n
            poles, basis = [], []
            for j in range(n):
                for k in range(m):
                    w = rng.uniform(.9,1.1)
                    p = [k/(m-1), j/(n-1), rng.uniform(-.12,.12)]
                    poles.append([(a+b)*w for a,b in zip(origin,p)]+[w])
                    basis.append(comb(m-1,k)*u**k*(1.-u)**(m-1-k)*comb(n-1,j)*v**j*(1.-v)**(n-1-j))
            net = [len(ku),ku,len(kv),kv,m,n,poles]
            h = [fsum(b*p[k] for b,p in zip(basis,poles)) for k in range(4)]
            point = [q/h[-1] for q in h[:3]]
        else:
            if form == 1:
                v *= height
                r,z = radius,v
            elif form == 2:
                v *= height
                r,z = radius+(other-radius)*v/height,v
            elif form == 3:
                v = rng.uniform(-1.54,1.54)
                r,z = radius*cos(v),radius*sin(v)
            else:
                v *= 2.*pi
                r,z = radius+other*cos(v),other*sin(v)
            offset = (r*cos(u),r*sin(u),z)
        if form != 5:
            point = [a+b for a,b in zip(origin,offset)]
        miss = i//6 % 7 == 0
        target = [x+100. for x in point] if miss else point
        args = (form,radius,other,height,origin,x,y,net,(u,v),target,1.e-7)
        row = ' '.join(map(str,flat([i,5,args])))+'\n'
        yield i,5,(args,point,miss),row.encode()


def smlib_derivatives(program, batch):
    """Evaluate identical positive-weight tensor inputs with NVIDIA's N_SrfDerivs."""
    rows = {}
    for i, kind, args, _ in batch:
        if kind == 5 and args[0][7]:
            _, ku, _, kv, m, n, poles = args[0][7]
            values = flat([m, n, len(ku)-m-1, len(kv)-n-1, 1, 1, ku, kv, poles, args[0][8]])
            rows[i] = ' '.join(map(str, values)) + '\n'
    if not rows:
        return {}
    with TemporaryDirectory() as directory:
        source, output = Path(directory)/'points.txt', Path(directory)/'derivatives.bin'
        source.write_text(''.join(rows.values()))
        subprocess.run([program, source, output, '1'], check=True, stdout=subprocess.DEVNULL)
        return {i: list(jet[:9]) for i, jet in zip(rows, iter_unpack('=18d', output.read_bytes()), strict=True)}


def probe_partials(inputs, point):
    """Differentiate the generating formulas and rational Bernstein basis."""
    form, radius, other, height, _, x, y, net, (u, v), _, _ = inputs
    if form == 0:
        return [*x, *y]
    if form == 5:
        _, _, _, _, m, n, controls = net
        basis, du, dv = [], [], []
        for j in range(n):
            for k in range(m):
                b = comb(m-1,k)*u**k*(1.-u)**(m-1-k)*comb(n-1,j)*v**j*(1.-v)**(n-1-j)
                basis.append(b)
                du.append(b*(k/u - (m-1-k)/(1.-u)))
                dv.append(b*(j/v - (n-1-j)/(1.-v)))
        w = fsum(b*p[3] for b, p in zip(basis, controls))
        return [fsum(b*(p[i]-point[i]*p[3]) for b, p in zip(rate, controls))/w
                for rate in (du, dv) for i in range(3)]
    r, dr, dz = radius, 0., 1.
    if form == 2:
        dr = (other-radius)/height
        r += dr*v
    elif form == 3:
        r, dr, dz = radius*cos(v), -radius*sin(v), radius*cos(v)
    elif form == 4:
        r, dr, dz = radius+other*cos(v), -other*sin(v), other*cos(v)
    return [-r*sin(u), r*cos(u), 0., dr*cos(u), dr*sin(u), dz]


def run(program, batch, timing=False):
    data = b''.join(row[-1] for row in batch)
    option = '--develop-time' if timing else '--develop-trial'
    result = subprocess.check_output([program, option], input=data)
    for row, line in zip(batch, result.splitlines(), strict=True):
        index, ns, *v = line.split()
        values = list(map(float, v))
        if int(index) != row[0] or not all(map(isfinite, values)):
            raise ValueError(('bad output', row[0]))
        yield int(ns), values


def split(kind, values):
    v = iter(values)
    def take(n):
        return [next(v) for _ in range(n)]
    if kind == 0:
        fields = [take(n) if next(v) else None for n in [2, 2, 4]]
    elif kind == 1:
        fields = [take(1), take(1), take(8), list(v) if next(v) else None]
    elif kind == 2:
        n = int(next(v))
        fields = [[n], [], [], [], []] if n else [None]*5
        for _ in range(n):
            for j, size in enumerate((2, 4, 1, 18)):
                fields[j+1].extend(take(size))
    elif kind == 3:
        tag = int(next(v))
        fields = [[tag, *v] if tag else None]
    elif kind == 5:
        fields = [[1.], take(9) if next(v) else None, take(2) if next(v) else None,
                  list(v) if next(v) else None] if next(v) else [None]*4
    else:
        zone, count = take(1), int(next(v))
        fields = [zone, take(12*count) if count else None, list(v) if next(v) else None]
    if list(v):
        raise ValueError(('trailing fields', kind))
    return dict(zip(NAMES[kind], fields, strict=True))


def close(a, b, tol=1.e-9):
    if a is None or b is None:
        return a is b
    return len(a) == len(b) and all(abs(x-y) <= tol*max(1., abs(x), abs(y)) for x, y in zip(a, b))


def spline_point(shape, t):
    _, knots, n, points = shape
    degree = len(knots)-n-1
    index = next((i for i in range(degree, n) if t < knots[i+1]), n-1)
    row = points[index-degree:index+1]
    for level in range(1, degree+1):
        for j in range(degree, level-1, -1):
            low = knots[index-degree+j]
            alpha = (t-low)/(knots[index+1+j-level]-low)
            row[j] = [(1.-alpha)*a+alpha*b for a, b in zip(row[j-1], row[j])]
    return [x/row[-1][-1] for x in row[-1][:-1]]


def check_flat(args, data, stats, divisions=8):
    chart, target, shape = args
    if data is None:
        return
    tag = data[0]
    if tag == 4:
        spans = int(data[1])
        if len(data) != 2+11*spans or spans == 0:
            raise ValueError('invalid span count')
        previous = 0.
        for j in range(spans):
            a, b, bound, *p = data[2+11*j:13+11*j]
            if not (previous == a < b and 0. <= bound <= target):
                raise ValueError('invalid subinterval or bound')
            previous = b
            stats['cubics'] += 1
            for i in range(divisions+1):
                f = i/divisions
                actual = [fsum(comb(3,k)*f**k*(1.-f)**(3-k)*p[2*k+axis]
                               for k in range(4)) for axis in range(2)]
                expected = chart_point(chart, spline_point(shape, a+(b-a)*f))
                gap = dist(actual, expected)
                stats['samples'] += 1
                stats['largest_gap'] = max(stats['largest_gap'], gap)
                stats['largest_fraction'] = max(stats['largest_fraction'], gap/target)
                if gap > bound + 1.e-12*max(1., hypot(*expected)):
                    raise ValueError(('outside bound', gap, bound))
        if previous != 1.:
            raise ValueError('incomplete coverage')
    else:
        for i in range(9):
            t = i/8.
            expected = chart_point(chart, spline_point(shape, t))
            if tag == 1:
                actual = [(1.-t)*a+t*b for a, b in zip(data[1:3], data[3:5])]
            elif tag == 2:
                angle = data[4]+t*data[5]
                actual = [data[1]+data[3]*cos(angle), data[2]+data[3]*sin(angle)]
            else:
                controls = [data[j:j+3] for j in range(1, len(data), 3)]
                actual = spline_point((*shape[:3], controls), t)
            if not close(expected, actual, 1.e-11):
                raise ValueError('incorrect exact edge')
            stats['exact_samples'] += 1


def audit(row, d, stats):
    i, kind, args, _ = row
    mode = (i//5) % 20
    if kind == 0:
        chart, uv, p, _ = args
        if mode not in (12, 13, 14, 15, 18, 19):
            if not close(d['chart_point'], p) or not close(d['chart_param'], uv):
                raise ValueError('chart round trip')
            du, dv = d['chart_jacobian'][:2], d['chart_jacobian'][2:]
            form, r, angle, depth, _, x, y = chart
            metric = [hypot(*du), hypot(*dv), fsum(a*b for a,b in zip(du,dv))]
            if form == 0:
                expected = [hypot(*x), hypot(*y), fsum(a*b for a,b in zip(x,y))]
            elif form == 1:
                expected = [r+depth, 1., 0.]
            else:
                expected = [r+uv[1]*tan(angle)+depth*cos(angle), 1./cos(angle), 0.]
            if not close(metric, expected, 1.e-11):
                raise ValueError('metric distortion')
            stats['metrics'] += 1
    elif kind == 1:
        _, _, a, b, tol, p = args
        nodes, polygon = d['hermite_nodes'], d['hermite_cubic']
        if nodes[0] != a or nodes[-1] != b or any(x >= y or (y-x)**4*d['hermite_fourth'][0]/384. > tol
                                                  for x, y in zip(nodes,nodes[1:])):
            raise ValueError('hermite nodes')
        for start, end, j in [(0,2,2),(4,6,6)]:
            if not close([3.*(polygon[end+t]-polygon[start+t])/(b-a) for t in range(2)], p[j:j+2]):
                raise ValueError('hermite derivative')
        stats['hermite'] += 1
    elif kind == 2 and d['smooth_pieces']:
        form, span, shape = args
        previous = span[0]
        for j in range(d['smooth_pieces'][0]):
            a, b = d['smooth_span'][2*j:2*j+2]
            if not previous == a < b:
                raise ValueError('smooth coverage')
            previous = b
            for l, t in enumerate([a, .5*(a+b), b]):
                first = 18*j+6*l
                point = d['smooth_at'][first:first+3]
                rate = d['smooth_at'][first+3:first+6]
                if hypot(*rate) > d['smooth_rates'][4*j]*(1.+1.e-12)+1.e-12:
                    raise ValueError('speed bound')
                if form == 4 and dist(point, spline_point(shape,t)) > d['smooth_slack'][j]+1.e-12:
                    raise ValueError('extraction error')
                stats['smooth_samples'] += 1
        if previous != span[1]:
            raise ValueError('missing end')
    elif kind == 3:
        if (d['flatten_curves'] is None) != (mode in (18,19)):
            raise ValueError('unexpected acceptance')
        check_flat(args, d['flatten_curves'], stats)
    elif kind == 4 and d['point_frames']:
        _, n, leave, _, points, _, _ = args
        frames = d['point_frames']
        if len(frames)!=n*12 or not close(frames[:3], points[0]) or not close(frames[-12:-9],points[-1]):
            raise ValueError('section endpoints')
        for j in range(n):
            if not close(frames[12*j+3:12*j+12], list(leave)+[0.]*6):
                raise ValueError('frame contract')
        stats['frames'] += n
    elif kind == 5:
        inputs, expected, miss = args
        if not d['surface_derivs'] or not close(expected,d['surface_derivs'][:3],1.e-11):
            raise ValueError('incorrect position')
        if not close(probe_partials(inputs,expected),d['surface_derivs'][3:],1.e-11):
            raise ValueError('incorrect partial derivatives')
        if not close(None if miss else inputs[8],d['surface_project']):
            raise ValueError('incorrect projection')
        net = inputs[7]
        if net:
            _, ku, _, kv, m, n, controls = net
            if d['surface_net'] != list(flat([m-1,n-1,m,n,ku,kv,controls])):
                raise ValueError('net layout')
        elif d['surface_net'] is not None:
            raise ValueError('unexpected approximation')
        stats['probe_checks'] += 1


def measure(programs, groups, rounds):
    report = {}
    for name, batch in groups.items():
        times = defaultdict(list)
        for r in range(rounds+1):
            results = {}
            for key in (list(programs) if r%2 else list(programs)[::-1]):
                data = list(run(programs[key], batch, True))
                results[key] = [values for _, values in data]
                if r:
                    times[key].append(sum(ns for ns, _ in data)/(8*len(batch)))
            for a, b in zip(*results.values(), strict=True):
                if not a[0] or not close(a, b):
                    raise ValueError(('unmatched timing', name))
        report[name] = dict(cases=len(batch), rounds_ns=times, median_ns={k:median(v) for k,v in times.items()})
        print(name, report[name]['median_ns'])
    return report


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ['reference', 'candidate', 'smlib']:
        parser.add_argument(name)
    parser.add_argument('report', type=Path)
    parser.add_argument('--count', type=int, default=2500)
    parser.add_argument('--inputs', type=Path)
    parser.add_argument('--timings', type=Path)
    parser.add_argument('--rounds', type=int, default=5)
    parser.add_argument('--probes', action='store_true')
    parser.add_argument('--smlib-surface', type=Path)
    args = parser.parse_args()
    if args.probes and not args.smlib_surface:
        parser.error('--probes requires --smlib-surface')
    if args.count < 100 or args.rounds < 1:
        parser.error('use at least 100 cases and one round')
    programs = dict(rust=args.reference, solid=args.candidate)
    stats, checks, issues = defaultdict(Counter), Counter(), defaultdict(list)
    selected = defaultdict(list)
    if args.inputs:
        args.inputs.write_bytes(b'')
    source = probes(args.count) if args.probes else cases(args.count)
    extra = Counter()
    refused = []
    while batch := list(islice(source, 500)):
        if args.inputs:
            with args.inputs.open('ab') as stream:
                stream.writelines(row[-1] for row in batch)
        data = [list(run(exe,batch)) for exe in programs.values()]
        sizes = ''.join(f'{row[2][0]}\n' for row in batch if row[1]==4)
        nv = iter(map(float,subprocess.check_output([args.smlib,'--zone'],input=sizes.encode()).split())) if sizes else iter(())
        tensors = smlib_derivatives(args.smlib_surface, batch) if args.probes else {}
        for row, (_, raw), (_, actual) in zip(batch,*data,strict=True):
            i, kind, inputs, _ = row
            ref, out = split(kind,raw), split(kind,actual)
            if kind == 4:
                ref['smlib_zone'] = [next(nv)]
                out['smlib_zone'] = out['zone_tolerance_for_size']
            if i in tensors:
                ref['smlib_surface_derivs'] = tensors[i]
                out['smlib_surface_derivs'] = out['surface_derivs']
                if out['surface_derivs']:
                    delta = max(abs(a-b) for a,b in zip(tensors[i],out['surface_derivs'],strict=True))
                    checks['max_smlib_delta'] = max(checks['max_smlib_delta'],delta)
            try:
                audit(row, out, checks)
            except (ValueError, IndexError, TypeError) as error:
                checks['failed'] += 1
                if len(issues['audit']) < 8:
                    issues['audit'].append([i,str(error)])
            for key, a in ref.items():
                b = out[key]
                stat = stats[key]
                stat['cases'] += 1
                tolerance = 0. if key in ('zone_tolerance_for_size', 'smlib_zone') else 1.e-9
                if key == 'zone_tolerance_for_size' and a != b:
                    gap = abs(a[0]-b[0])
                    stat['max_delta'] = max(stat['max_delta'], gap)
                    stat['max_ulp'] = max(stat['max_ulp'], gap/ulp(a[0]))
                if close(a, b, tolerance):
                    stat['both_empty' if a is None else 'matched'] += 1
                else:
                    stat['difference'] += 1
                    if key == 'surface_project' and inputs[0][0] == 0 and inputs[2] and a is not None and b is None:
                        frame = inputs[0]
                        delta = abs(frame[9][2]-frame[4][2])
                        if delta > frame[10]:
                            stat['plane_out_of_band'] += 1
                    if key == 'flatten_curves' and a is None and b and b[0] == 4:
                        check_flat(inputs,b,extra,1024)
                        refused.append(row)
                    if len(issues[key]) < 10:
                        issues[key].append(dict(id=i, rust=a and a[:16], solid=b and b[:16]))
            if i < 2500 and kind in (2,3) and raw[0] and close(raw,actual):
                if kind == 2 and inputs[0]==4:
                    selected['smooth_spline'].append(row)
                if kind == 3:
                    selected['cone_cubics' if raw[0]==4 else 'exact_edges'].append(row)
        if list(nv):
            raise ValueError('trailing SMLib zones')
    if refused:
        import os
        trace = subprocess.run([args.reference,'--develop-trial'],check=True,capture_output=True,
                               input=b''.join(row[-1] for row in refused),
                               env={**os.environ,'TS_DEVELOP_TRACE':'1'})
        extra['rust_errors'] = trace.stderr.decode().splitlines()
    report = dict(seed=SEED+int(args.probes), count=args.count, stats=stats,
                  independent=checks, rechecked=extra, differences=issues)
    args.report.write_text(json.dumps(report,indent=2,allow_nan=False)+'\n')
    print(args.count, [(k, v['difference']) for k,v in stats.items() if v['difference']], checks, flush=True)
    if args.timings:
        times = measure(programs, selected, args.rounds)
        args.timings.write_text(json.dumps(times,indent=2)+'\n')
    if issues:
        raise SystemExit(1)


if __name__=='__main__':
    main()
