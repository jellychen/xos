"""Compare SMLib degree reduction records and check Cartesian deviation independently."""

import argparse
from collections import Counter
from contextlib import nullcontext
import json
import math
from pathlib import Path
import runpy
import statistics
import struct
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parent
ELEVATION = runpy.run_path(str(HERE/'smlib-elevation.py'))
SHARED = ELEVATION['SHARED']
MODES = ('once', 'repeated', 'planar')
LIMIT = sys.float_info.max


def fixtures(args):
    """Emit a curve and the operation, exact tolerance and optional expected status."""
    if args.joints:
        for _, (p, q, u, v, controls), _, _ in ELEVATION['fixtures'](
                args.seed, args.count, False, True, joints=args.joints):
            yield (p,q,u,v,[(x,y,0.,1.) for x,y,z,w in controls]), 2, LIMIT, p>1
        return
    if args.boundaries:
        for i in range(args.count):
            # For these parabolas the midpoint error is exactly half the height.
            height = math.ldexp(1.+i/args.count, i%41-20)
            weight = (1., .5, 2., 4.)[i%4]
            net = [(0.,0.,0.,weight), (weight,weight*height,0.,weight), (2.*weight,0.,0.,weight)]
            for direction in (0., height*.5, math.inf):
                tol = math.nextafter(height*.5, direction)
                yield (2,0,[0.]*3+[1.]*3,[],net), 0, tol, tol>=height*.5
        return
    for i, (_, source, _, invalid) in enumerate(ELEVATION['fixtures'](
            args.seed, args.count, args.stress, True, args.modeling)):
        if invalid:
            continue
        p,q,u,v,net = source
        # Mix exact reductions, budget exhaustion, and unconstrained approximations.
        if i%13 == 0:
            net = [(1.,2.,0.,1.)]*len(net)
            source = (p,q,u,v,net)
        tol = (0.,1.e-9,.1,1.,10.,1.e8,1.e30)[i%7]
        yield source, 0, tol, False if p == 1 else None
        yield source, 1, tol, True
        planar = [(x,y,0.,1.) for x,y,z,w in net]
        yield (p,q,u,v,planar), 2, LIMIT, p>1


def generate(path, args):
    with path.open('wb') as f:
        for (p,_,knots,_,net),mode,tol,_ in fixtures(args):
            f.write(struct.pack('=6Id',p,0,len(knots),0,0,mode,tol))
            f.write(SHARED['pack'](knots))
            f.write(b''.join(ELEVATION['POLE'].pack(*point) for point in net))


def check_shape(source, target, mode, tol, stats):
    p,_,knots,_,net = source
    q,_,out,_,poles = target
    if (q != p-1 if mode != 1 else q > p):
        raise ValueError('wrong target degree')
    expected = Counter(knots)
    expected.subtract({u:p-q for u in expected})
    if out != sorted(expected.elements()) or poles[0] != net[0] or poles[-1] != net[-1]:
        raise ValueError('wrong knots or endpoints')
    if min(h[3] for h in poles)<=0.:
        stats['nonpositive'] += 1
    if p == q:
        if source != target:
            raise ValueError('rejected edit changed curve')
        stats['unchanged'] += 1
        return 0.
    stations = sorted(set(knots))
    steps = 8 if p<=5 else 4
    params = [a+(b-a)*i/steps for a,b in zip(stations,stations[1:]) for i in range(steps)]
    params.append(knots[-1])
    stats['samples'] += len(params)
    maximum = 0.
    for t in params:
        a = ELEVATION['point'](source,t,0.)
        b = ELEVATION['point'](target,t,0.)
        if b is None:
            stats['singular'] += 1
            break
        maximum = max(maximum,math.dist(a,b))
    if maximum > tol:
        stats['over_budget'] += 1
    return maximum


def compare(args, native, reference, checked):
    counts = {name:Counter() for name in MODES}
    different, failed, worst = [], [], {}
    gate = checked.open('rb') if checked else nullcontext()
    with native.open('rb') as left, reference.open('rb') as right, gate as verified:
        for index,(source,mode,tol,status) in enumerate(fixtures(args)):
            name = MODES[mode]
            stats = counts[name]
            stats['calls'] += 1
            a,b = (left.read(8),right.read(8)) if not mode else (b'',b'')
            local,result = ELEVATION['read'](left)
            ref,original = ELEVATION['read'](right)
            if (status is not None and (bool(result)!=status or bool(original)!=status)):
                stats['unexpected_status'] += 1
            if a!=b or local!=ref:
                stats['different'] += 1
                if a!=b:
                    stats['error_difference'] += 1
                if bool(result)!=bool(original):
                    stats['status_difference'] += 1
                if len(different)<16:
                    different.append(index)
            accepted = False
            if verified:
                block,value = ELEVATION['read'](verified)
                if mode == 2:
                    if block!=local:
                        raise ValueError(('unstable planar output',index))
                elif value:
                    if tol<=0. or block!=local:
                        raise ValueError(('verified edit changed native result',index))
                    accepted = True
                    stats['checked_accepted'] += 1
                    if value[0] < source[0]:
                        stats['checked_changed'] += 1
                elif result:
                    stats['checked_rejected'] += 1
                    if tol == 0.:
                        stats['zero_budget'] += 1
            if not result:
                stats['rejected'] += 1
                continue
            before = stats['nonpositive']+stats['singular']+stats['over_budget']
            gap = check_shape(source,result,mode,tol,stats)
            if before != stats['nonpositive']+stats['singular']+stats['over_budget']:
                if accepted:
                    raise ValueError(('unsafe result accepted',index))
                stats['shape_failed'] += 1
                if len(failed)<16:
                    failed.append(index)
            if name not in worst or gap>worst[name]['distance']:
                worst[name] = dict(index=index,distance=gap,degree=source[0],tolerance=tol)
        if left.read(1) or right.read(1):
            raise ValueError('trailing output')
    return dict(groups={k:v for k,v in counts.items() if v},worst=worst,
                different_examples=different,shape_examples=failed)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('native',type=Path)
    parser.add_argument('reference',type=Path)
    parser.add_argument('report',type=Path)
    parser.add_argument('--count',type=int,default=4096)
    parser.add_argument('--seed',type=int,default=26191)
    parser.add_argument('--runs',type=int,default=1)
    parser.add_argument('--baseline',action='store_true',help='replay an older planar-only executable')
    kind = parser.add_mutually_exclusive_group()
    kind.add_argument('--joints',choices=['regular','irregular'])
    kind.add_argument('--boundaries',action='store_true')
    kind.add_argument('--modeling',action='store_true')
    kind.add_argument('--stress',action='store_true')
    args = parser.parse_args()
    if args.baseline and not args.joints:
        parser.error('the baseline driver only supports planar data')
    if min(args.count,args.runs) < 1:
        parser.error('expected positive counts')
    digest = SHARED['digest']
    with tempfile.TemporaryDirectory() as tmp:
        source,native,reference = (Path(tmp)/name for name in ('source','native','reference'))
        checked = None if args.joints else Path(tmp)/'checked'
        generate(source,args)
        times = {'native':[], 'reference':[]}
        if checked:
            times['checked'] = []
        for r in range(args.runs):
            order = [('native',args.native,native),('reference',args.reference,reference)]
            for name,exe,dest in (reversed(order) if r%2 else order):
                times[name].append(int(subprocess.check_output([exe,source,dest,'--reduce']))/1.e6)
            if checked:
                times['checked'].append(int(subprocess.check_output(
                    [args.native,source,checked,'--reduce-checked']))/1.e6)
            if not r:
                report = compare(args,native,reference,checked)
                if checked:
                    report['checked_sha256'] = digest(checked)
                report.update(reference=SHARED['REFERENCE'],seed=args.seed,count=args.count,
                              stress=args.stress,modeling=args.modeling,boundaries=args.boundaries,
                              joints=args.joints,input_sha256=digest(source),native_sha256=digest(native),
                              reference_sha256=digest(reference))
                if report['different_examples']:
                    break
            elif (digest(native),digest(reference))!=(report['native_sha256'],report['reference_sha256']):
                raise ValueError('unstable output')
            elif checked and digest(checked)!=report['checked_sha256']:
                raise ValueError('unstable checked output')
        if args.runs>1 and len(times['native'])==args.runs:
            report['milliseconds'] = times
            report['median_ms'] = {k:statistics.median(v[1:]) for k,v in times.items()}
        args.report.write_text(json.dumps(report,indent=2,allow_nan=False)+'\n')
        print(report['groups'],report.get('median_ms'))
        if any(s.get(k) for s in report['groups'].values()
               for k in ('different','shape_failed','unexpected_status')):
            raise SystemExit(1)


if __name__=='__main__':
    main()
