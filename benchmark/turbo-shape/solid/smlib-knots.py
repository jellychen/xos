"""Compare native knot removal, protected parameters and composed full-joint edits."""

import argparse
from collections import Counter
from contextlib import nullcontext
import hashlib
import json
import math
from pathlib import Path
import random
import runpy
import statistics
import struct
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
EDIT = runpy.run_path(str(HERE/'smlib-elevation.py'))
SHARED = EDIT['SHARED']
OPS = ('error','single','global','constrained','joints')
HEADER = struct.Struct('=5Idd')


def fixtures(args):
    """Use the original SolidCore joint inputs or seeded clamped curves and rational controls."""
    if args.joints:
        get = runpy.run_path(str(HERE/'joints.py'))['cases']
        for row in get(args.count,args.seed,args.joints=='irregular'):
            p,n = row[1:3]
            a = 8+p+n
            xyz = [row[i:i+4] for i in range(a,a+4*n,4)]
            for weighted in (False, True):
                net = [(x*w,y*w,z*w,w) if weighted else (x,y,z,1.) for x,y,z,w in xyz]
                yield (p,0,row[7:a],[],net),4,0,0.,row[4],[]
        return
    rng = random.Random(args.seed)
    for i in range(args.count):
        p = 1+i%(5 if args.modeling else 16)
        if args.edges:
            t = (.125,.25,.5,.75)[i%4]
            w = (1.,.5,2.,4.)[(i//4)%4]
            h = math.ldexp(1.+i/args.count, i%31-15)
            source = (1,0,[0.,0.,t,1.,1.],[],[(0.,0.,0.,w),(t*w,h*w,0.,w),(w,0.,0.,w)])
            for target in (0.,h,math.inf):
                tol = math.nextafter(h,target)
                for op in (1,2,3):
                    yield source,op,1,t,tol,[(0.,1)] if op==3 else []
            continue
        lo,hi = rng.choice([(0.,1.),(-3.,4.),(5.,5.25)])
        if args.stress:
            lo,hi = 0.,1.
            v = 2.**(-[9,22,41,14,32][(i//16)%5])
            inside = [v,.5,1.-v]
        else:
            inside = [lo+(hi-lo)*x/1024 for x in sorted(rng.sample(range(1,1024),rng.randint(1,7)))]
        knots = [lo]*(p+1)
        for j,x in enumerate(inside):
            m = (p,1,rng.randint(1,p),max(1,p-1))[(i//5+j)%4]
            knots.extend([x]*m)
        knots.extend([hi]*(p+1))
        net = []
        rational = rng.getrandbits(1)
        for j in range(len(knots)-p-1):
            w = rng.uniform(.2,2.5) if rational else 1.
            point = (rng.uniform(-1.,1.),rng.uniform(-2.,2.),rng.uniform(-3.,3.))
            net.append((*[v*w for v in point],w))
        if i%13==0:
            net = [(1.,2.,0.,1.)]*len(net)
        t = rng.choice(inside)
        if i%31==1:
            t = lo
        elif i%31==2:
            t = hi
        elif i%31==3:
            t = (lo+inside[0])*.5
        tol = (0.,1.e-8,.125,.75,2.,10.,1.e10)[i%7]
        params = [(rng.choice([lo,hi,*inside,rng.uniform(lo,hi)]),rng.randint(1,3))
                  for _ in range(1+i%3)]
        source = (p,0,knots,[],net)
        limit = (0,1,2,p,2*p)[(i//7)%5]
        for op in range(4):
            yield source,op,limit,t,tol,params if op==3 else []


def generate(path,args):
    with path.open('wb') as f:
        for (p,_,knots,_,net),op,limit,t,tol,params in fixtures(args):
            f.write(HEADER.pack(p,len(knots),op,limit,len(params),t,tol))
            f.write(SHARED['pack'](knots))
            f.write(b''.join(EDIT['POLE'].pack(*h) for h in net))
            for u,kind in params:
                f.write(struct.pack('=dI',u,kind))


def tangent(curve,t):
    """Differentiate the homogeneous spline and then apply the quotient rule."""
    p,_,u,_,net = curve
    h = EDIT['COEFFICIENTS'](u,p,len(net),t)
    d = EDIT['COEFFICIENTS'](u[1:-1],p-1,len(net)-1,t)
    position = [math.fsum(a*net[i][k] for i,a in h) for k in range(4)]
    derivative = [math.fsum(a*p*(net[i+1][k]-net[i][k])/(u[i+p+1]-u[i+1]) for i,a in d)
                  for k in range(4)]
    return [(v-x*derivative[3]/position[3])/position[3]
            for x,v in zip(position[:3],derivative[:3])]


def check(source,result,op,limit,t,tol,params,stats):
    p,_,knots,_,net = source
    if source == result:
        stats['unchanged'] += 1
        return 0.
    q,_,out,_,poles = result
    removed = Counter(knots)-Counter(out)
    if (p!=q or not removed or Counter(out)-Counter(knots) or
            net[0]!=poles[0] or net[-1]!=poles[-1]):
        raise ValueError('invalid knot removal')
    if op==1 and (list(removed)!=[t] or removed[t]>limit):
        raise ValueError('wrong selected knot or count')
    if op==4 and any(knots.count(u)!=p for u in removed):
        raise ValueError('edited a non-joint')
    stats['removed'] += sum(removed.values())
    if min(h[3] for h in poles)<=0.:
        stats['nonpositive'] += 1
    breaks = sorted(set(knots))
    stations = [a+(b-a)*j/4 for a,b in zip(breaks,breaks[1:]) for j in range(4)]+[breaks[-1]]
    stations.extend(u for u,_ in params)
    stats['samples'] += len(stations)
    gap = 0.
    for u in stations:
        before,after = EDIT['point'](source,u,0.),EDIT['point'](result,u,0.)
        if after is None:
            stats['singular'] += 1
            break
        gap = max(gap,math.dist(before,after))
    for u,kind in params:
        if kind!=2:
            a,b = EDIT['point'](source,u,0.), EDIT['point'](result,u,0.)
            stats['point_checks'] += 1
            if math.dist(a,b)>1.e-10*max(1.,math.hypot(*a)):
                stats['point_failed'] += 1
        if kind!=1:
            a,b = tangent(source,u),tangent(result,u)
            stats['tangent_checks'] += 1
            if math.dist(a,b)>1.e-8*max(1.,math.hypot(*a)):
                stats['tangent_failed'] += 1
                if u in (knots[0],knots[-1]):
                    stats['endpoint_tangent_failed'] += 1
    if gap>tol:
        stats['over_budget'] += 1
    return gap


def read(f,op):
    if not op:
        a = f.read(8)
        return a,struct.unpack('=d',a)[0]
    count = f.read(4)
    record,curve = EDIT['read'](f)
    return count+record,curve


def compare(args,native,reference,checked):
    counts = {name:Counter() for name in OPS}
    worst, differences, failures, constraints = {},[],[],[]
    guarded = Counter()
    previous_format = hashlib.sha256()
    extra = checked.open('rb') if checked else nullcontext()
    with native.open('rb') as left, reference.open('rb') as right, extra as safety:
        for index,(source,op,limit,t,tol,params) in enumerate(fixtures(args)):
            name = OPS[op]
            stats = counts[name]
            stats['calls'] += 1
            a,result = read(left,op)
            b,original = read(right,op)
            if a!=b:
                stats['different'] += 1
                if len(differences)<24:
                    differences.append(index)
            if not op:
                if (result<0.) != (t not in source[2][source[0]+1:len(source[4])]):
                    stats['unexpected_status'] += 1
                continue
            approved = False
            if safety:
                approved = struct.unpack('=?',safety.read(1))[0]
                if approved:
                    if not result:
                        raise ValueError(('missing accepted output',index))
                    stats['certified'] += 1
                    if source!=result:
                        stats['certified_changes'] += 1
                if op==4:
                    bound = struct.unpack('=d',safety.read(8))[0]
                    record,limited = EDIT['read'](safety)
                    # Recreate the legacy driver's unused copy count and curve record.
                    previous_format.update(bytes(4))
                    previous_format.update(record)
                    guarded['calls'] += 1
                    if record!=b[4:]:
                        guarded['different'] += 1
                    deviation = check(source,limited,op,limit,t,tol,params,guarded)
                    if not (deviation <= bound+1.e-12 and 0. <= bound <= tol):
                        raise ValueError(('invalid joint bound',index,bound,deviation))
            if not result:
                stats['rejected'] += 1
                if op!=1 or source[2][0]<t<source[2][-1]:
                    stats['unexpected_status'] += 1
                continue
            if op==1 and struct.unpack('=I',a[:4])[0]!=len(source[4])-len(result[4]):
                raise ValueError('inconsistent removal count')
            if args.edges and (result!=source)!=(tol>=source[4][1][1]/source[4][1][3]):
                stats['threshold_failed'] += 1
            before = stats['nonpositive']+stats['over_budget']+stats['singular']
            prior = stats['point_failed']+stats['tangent_failed']
            gap = check(source,result,op,limit,t,tol,params,stats)
            if prior != stats['point_failed']+stats['tangent_failed']:
                if approved:
                    raise ValueError(('accepted changed constraint',index))
                stats['constraint_failed'] += 1
                if len(constraints)<24:
                    constraints.append(index)
            if before!=stats['nonpositive']+stats['over_budget']+stats['singular']:
                if approved:
                    raise ValueError(('certified displacement violation',index,gap,tol))
                stats['shape_failed'] += 1
                if len(failures)<24:
                    failures.append(index)
            if name not in worst or gap>worst[name]['distance']:
                worst[name] = dict(index=index,distance=gap,degree=source[0],tolerance=tol)
        if left.read(1) or right.read(1) or (safety and safety.read(1)):
            raise ValueError('trailing output')
    if guarded:
        guarded['output_sha256'] = previous_format.hexdigest()
    return dict(groups={k:v for k,v in counts.items() if v},worst=worst,guarded_joints=guarded,
                different_examples=differences,shape_examples=failures,constraint_examples=constraints)


def basis_trial(args, source, native, reference):
    """Compare every basis value used by the editing code, including unit fallbacks."""
    with source.open('wb') as f:
        for (p,_,u,_,_),op,*_ in fixtures(args):
            if op==0:
                f.write(HEADER.pack(p,len(u),5,0,0,0.,0.))
                f.write(SHARED['pack'](u))
    for exe,dest in [(args.native,native),(args.reference,reference)]:
        subprocess.check_output([exe,source,dest])
    stats,examples = Counter(),[]
    with native.open('rb') as left, reference.open('rb') as right:
        for (p,_,u,_,net),op,*_ in fixtures(args):
            if op!=0:
                continue
            stats['vectors'] += 1
            size = 9+16*(p+1)
            for index in range(len(net)):
                a,b = left.read(size),right.read(size)
                if len(a)!=size or len(b)!=size:
                    raise ValueError('short extrema record')
                stats['bases'] += 1
                stats['spans'] += p+1
                if not b[8]:
                    stats['fallback'] += 1
                if a!=b:
                    if a[:8]!=b[:8]:
                        stats['different_peak'] += 1
                    if a[8:]!=b[8:]:
                        stats['different_spans'] += 1
                    if len(examples)<10:
                        examples.append([stats['vectors']-1,index])
        if left.read(1) or right.read(1) or stats['vectors']!=args.count:
            raise ValueError('incorrect number of extrema records')
    digest = SHARED['digest']
    report = dict(reference=SHARED['REFERENCE'],seed=args.seed,count=args.count,stress=args.stress,
                  modeling=args.modeling,input_sha256=digest(source),native_sha256=digest(native),
                  reference_sha256=digest(reference),stats=stats,examples=examples)
    args.report.write_text(json.dumps(report,indent=2)+'\n')
    print(stats,examples)
    if examples:
        raise SystemExit(1)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('native',type=Path)
    parser.add_argument('reference',type=Path)
    parser.add_argument('report',type=Path)
    parser.add_argument('--count',type=int,default=4096)
    parser.add_argument('--seed',type=int,default=55201)
    parser.add_argument('--runs',type=int,default=1)
    parser.add_argument('--extrema',action='store_true',help='check all active basis supports')
    parser.add_argument('--baseline',action='store_true',help='old guarded full-joint driver only')
    kind = parser.add_mutually_exclusive_group()
    kind.add_argument('--joints',choices=['regular','irregular'])
    kind.add_argument('--edges',action='store_true')
    kind.add_argument('--modeling',action='store_true')
    kind.add_argument('--stress',action='store_true')
    args = parser.parse_args()
    if args.extrema and (args.edges or args.joints or args.runs!=1):
        parser.error('basis checks need one pass over a mixed-degree or modeling corpus')
    if args.baseline and not args.joints:
        parser.error('the previous driver only supports full joints')
    if min(args.count,args.runs)<1:
        parser.error('expected positive counts')
    digest = SHARED['digest']
    with tempfile.TemporaryDirectory() as temp:
        source,native,reference = (Path(temp)/key for key in ('source','native','reference'))
        if args.extrema:
            return basis_trial(args,source,native,reference)
        generate(source,args)
        times = {'native':[], 'reference':[]}
        for run in range(args.runs):
            order = [('native',args.native,native),('reference',args.reference,reference)]
            for name,exe,dest in (reversed(order) if run%2 else order):
                times[name].append(int(subprocess.check_output([exe,source,dest]))/1.e6)
            if not run:
                checked = None
                if not args.baseline:
                    checked = Path(temp)/'safety'
                    replay = Path(temp)/'replay'
                    subprocess.check_output([args.native,source,replay,checked])
                    if digest(replay)!=digest(native):
                        raise ValueError('verification altered the native output')
                report = compare(args,native,reference,checked)
                if checked:
                    report['checked_sha256'] = digest(checked)
                report.update(reference=SHARED['REFERENCE'],seed=args.seed,count=args.count,
                              stress=args.stress,modeling=args.modeling,edges=args.edges,
                              joints=args.joints,input_sha256=digest(source),native_sha256=digest(native),
                              reference_sha256=digest(reference))
                if report['different_examples']:
                    break
            elif (digest(native),digest(reference))!=(report['native_sha256'],report['reference_sha256']):
                raise ValueError('unstable output')
        if args.runs>1 and len(times['native'])==args.runs:
            report['milliseconds'] = times
            report['median_ms'] = {k:statistics.median(v[1:]) for k,v in times.items()}
        args.report.write_text(json.dumps(report,indent=2,allow_nan=False)+'\n')
        print(report['groups'],report.get('median_ms'))
        if any(s.get(k) for s in report['groups'].values()
               for k in ('different','shape_failed','unexpected_status','threshold_failed','point_failed','tangent_failed')):
            raise SystemExit(1)


if __name__=='__main__':
    main()
