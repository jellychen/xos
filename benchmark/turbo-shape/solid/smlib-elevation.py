"""Compare whole SMLib degree elevation records and independently sample the input and result."""

import argparse
from collections import Counter
from contextlib import nullcontext
import json
import math
from pathlib import Path
import random
import runpy
import statistics
import struct
import subprocess
import tempfile

SHARED = runpy.run_path(str(Path(__file__).with_name('smlib-interpolation.py')))
HEADER = struct.Struct('=6I')
SHAPE = struct.Struct('=4I')
POLE = struct.Struct('=4d')
COEFFICIENTS = SHARED['coefficients']
GROUPS = ('curve', 'surface_u', 'surface_v')


def fixtures(seed, count, stress, curves, modeling=False, joints=None):
    """Generate nonuniform clamped and discontinuous spaces and both tensor orientations."""
    if joints:
        data = runpy.run_path(str(Path(__file__).with_name('joints.py')))
        for row in data['cases'](count,seed,joints=='irregular'):
            p,n = row[1:3]
            end = 8+p+n
            net = [tuple(row[i:i+3]+[1.]) for i in range(end,end+4*n,4)]
            yield 0, (p,0,row[7:end],[],net), p+1, False
        return
    rng = random.Random(seed)
    for index in range(count):
        group = 0 if curves else index % 3
        axis = int(group == 2)
        case = index if curves else index//3
        p = 1+case % 16
        mode = case//16 % 10
        degree = p if mode == 8 or p == 16 else rng.randint(p+1, 16)
        if modeling:
            p = 1+case % 5
            degree = rng.randint(p+1, 8)
            mode = case//5 % 8
        n = 1 if mode == 0 else rng.randint(2, 7)
        lo, hi = rng.choice([(0., 1.), (-21., -1.), (4., 4.5), (-.125, 7.)])
        steps = [rng.uniform(.55, 1.45) for _ in range(n)]
        inside = [lo+(hi-lo)*math.fsum(steps[:i])/math.fsum(steps) for i in range(1, n)]
        if stress:
            lo, hi = 0., 1.
            degree = min(16,p+2)
            small = 2.**(-[9, 22, 41, 14, 32][mode % 5])
            inside = [small,.5,1.-small]
        knots = [lo]*(p+1)
        for i, t in enumerate(inside):
            mult = rng.randint(1,p)
            if stress:
                mult = p if i == 1 else 1
            elif mode in (1, 5):
                mult = 1
            elif mode == 2:
                mult = p
            elif mode == 9 and not i:
                mult = p+1
            knots.extend([t]*mult)
        knots.extend([hi]*(p+1))
        length = len(knots)-p-1
        other = rng.randint(1,4) if group else 0
        lines = other+1
        cross = [-1.]*(other+1)+[2.]*(other+1) if group else []
        if group and case % 1200 == 317:
            lines = 2048
            cross = [-1.]*(other+1)+[-1.+3.*k/(lines-other) for k in range(1,lines-other)]+[2.]*(other+1)
        u,v = (cross,knots) if axis else (knots,cross)
        a,b = (other,p) if axis else (p,other)
        weighted = bool(rng.getrandbits(1))
        controls = []
        for j in range(length if axis else lines):
            for i in range(lines if axis else length):
                w = rng.uniform(.35, 2.) if weighted else 1.
                controls.append(((i+.25*rng.random())*w, (j-.5*rng.random())*w,
                                 rng.uniform(-4.,4.)*w, w))
        yield group, (a,b,u,v,controls), degree, (mode == 9 and not stress)


def generate(path, options):
    with path.open('wb') as stream:
        for group, (a,b,u,v,controls), degree, _ in fixtures(*options):
            stream.write(HEADER.pack(a,b,len(u),len(v),int(group == 2),degree))
            stream.write(SHARED['pack'](u+v))
            stream.write(b''.join(POLE.pack(*pole) for pole in controls))


def read(stream):
    header = stream.read(SHAPE.size)
    p,q,m,n = SHAPE.unpack(header)
    if not p:
        if q or m or n:
            raise ValueError('invalid failure record')
        return header, None
    if p>16 or q>16 or m<2*p+2 or (q and n<2*q+2) or max(m,n)>65536:
        raise ValueError('invalid output dimension')
    size = (m-p-1)*(n-q-1 if q else 1)
    knots = stream.read(8*(m+n))
    poles = stream.read(size*POLE.size)
    if len(poles) != size*POLE.size:
        raise ValueError('truncated net')
    k = list(struct.unpack(f'={m+n}d', knots))
    controls = list(POLE.iter_unpack(poles))
    if not all(math.isfinite(x) for x in k) or not all(math.isfinite(x) for h in controls for x in h):
        raise ValueError('nonfinite output')
    return header+knots+poles, (p,q,k[:m],k[m:],controls)


def point(shape, u, v):
    """Independent Cox-de Boor evaluation of the rational tensor with accurate sums."""
    a,b,s,t,net = shape
    width = len(s)-a-1
    x = COEFFICIENTS(s,a,width,u)
    y = COEFFICIENTS(t,b,len(t)-b-1,v) if b else [(0,1.)]
    terms = [(r*c,net[i+width*j]) for i,r in x for j,c in y]
    h = [math.fsum(f*p[k] for f,p in terms) for k in range(4)]
    return [c/h[3] for c in h[:3]] if h[3] else None


def check_shape(source, result, axis, degree):
    """Check exact multiplicities, span endpoints and midpoints along three tensor sections."""
    k = source[axis+2]
    expected = Counter(k)
    expected.update({x: degree-source[axis] for x in set(k)})
    if (result[axis]!=degree or result[1-axis]!=source[1-axis] or
            result[3-axis]!=source[3-axis] or result[axis+2]!=sorted(expected.elements())):
        raise ValueError('wrong degree or knot vector')
    knots = sorted(expected)
    stations = knots+[(a+b)*.5 for a,b in zip(knots,knots[1:])]
    other = source[3-axis]
    cross = [-1.,.137,2.] if other else [0.]
    maximum, singular = 0., False
    for t in stations:
        for s in cross:
            uv = (s,t) if axis else (t,s)
            x, y = point(source,*uv), point(result,*uv)
            if y is None:
                singular = True
            else:
                maximum = max(maximum,math.dist(x,y))
    return len(cross)*len(stations), maximum, singular


def compare(options, native, reference, checked):
    counts = {key: Counter() for key in GROUPS}
    worst, differences, failures = {}, [], []
    gate = checked.open('rb') if checked else nullcontext()
    with native.open('rb') as left, reference.open('rb') as right, gate as guarded:
        for index, (group, source, degree, invalid) in enumerate(fixtures(*options)):
            name = GROUPS[group]
            stats = counts[name]
            stats['cases'] += 1
            a, output = read(left)
            b, original = read(right)
            if a != b:
                stats['different'] += 1
                if len(differences)<16:
                    differences.append(index)
            if output is None:
                stats['rejected'] += 1
            if invalid != (output is None) or invalid != (original is None):
                stats['unexpected_status'] += 1
            accepted = False
            if guarded:
                block, value = read(guarded)
                accepted = value is not None
                if accepted and (block != a or invalid):
                    raise ValueError(('checked edit changed output or accepted invalid data', index))
                if accepted:
                    stats['checked_accepted'] += 1
                elif output:
                    stats['checked_rejected'] += 1
            if output is None or invalid:
                continue
            samples, gap, singular = check_shape(source,output,int(group==2),degree)
            nonpositive = min(h[3] for h in output[4]) <= 0.
            stats['samples'] += samples
            stats['nonpositive'] += nonpositive
            stats['singular'] += singular
            if gap > 1.e-10 or nonpositive or singular:
                if accepted:
                    raise ValueError(('checked edit missed a sampled violation',index,gap))
                stats['shape_failed'] += 1
                if len(failures)<16:
                    failures.append(index)
            if name not in worst or gap>worst[name]['distance']:
                worst[name] = dict(index=index,distance=gap,degree=degree)
        if left.read(1) or right.read(1) or (guarded and guarded.read(1)):
            raise ValueError('trailing output')
    return dict(groups={key:stats for key,stats in counts.items() if stats},
                worst=worst,different_examples=differences,shape_examples=failures)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('native',type=Path)
    parser.add_argument('reference',type=Path)
    parser.add_argument('report',type=Path)
    parser.add_argument('--seed',type=int,default=71843)
    parser.add_argument('--count',type=int,default=10080)
    parser.add_argument('--stress',action='store_true')
    parser.add_argument('--modeling',action='store_true',help='source degrees one to five, targets up to eight')
    parser.add_argument('--curves',action='store_true')
    parser.add_argument('--runs',type=int,default=1)
    parser.add_argument('--joints',choices=('regular','irregular'),help='replay the SolidCore set_degree corpus')
    parser.add_argument('--baseline',action='store_true',help='older comparison executable without --checked')
    args = parser.parse_args()
    if min(args.runs,args.count)<1:
        parser.error('positive count and run count required')
    if (args.stress and args.modeling) or (args.joints and (args.stress or args.modeling or args.curves)):
        parser.error('choose one degree range')
    options = args.seed,args.count,args.stress,args.curves,args.modeling,args.joints
    digest = SHARED['digest']
    with tempfile.TemporaryDirectory() as tmp:
        source,native,reference = (Path(tmp)/name for name in ('source','native','reference'))
        generate(source, options)
        times = {'native':[], 'reference':[]}
        checked = None if args.baseline else Path(tmp)/'checked'
        if checked:
            times['checked'] = []
        for r in range(args.runs):
            order = [('native',args.native,native),('reference',args.reference,reference)]
            for name,exe,dest in (reversed(order) if r%2 else order):
                times[name].append(int(subprocess.check_output([exe, source, dest]))/1.e6)
            if checked:
                times['checked'].append(int(subprocess.check_output([args.native,source,checked,'--checked']))/1.e6)
            if not r:
                report = compare(options,native,reference,checked)
                if args.joints:
                    report['joints'] = args.joints
                if checked:
                    report['checked_sha256'] = digest(checked)
                report.update(reference=SHARED['REFERENCE'],seed=args.seed,count=args.count,
                              stress=args.stress,curves=args.curves,modeling=args.modeling,input_sha256=digest(source),
                              native_sha256=digest(native),reference_sha256=digest(reference))
                if report['different_examples'] or report['shape_examples']:
                    break
            elif (digest(native),digest(reference))!=(report['native_sha256'],report['reference_sha256']):
                raise ValueError('unstable output')
            elif checked and digest(checked)!=report['checked_sha256']:
                raise ValueError('unstable verified output')
        if args.runs>1 and len(times['native'])==args.runs:
            report['milliseconds'] = times
            report['median_ms'] = {key:statistics.median(v[1:]) for key,v in times.items()}
        args.report.write_text(json.dumps(report,indent=2,allow_nan=False)+'\n')
        print(report['groups'], report.get('median_ms'))
        if any(g.get(key) for g in report['groups'].values()
               for key in ('different','unexpected_status','shape_failed')):
            raise SystemExit(1)


if __name__=='__main__':
    main()
