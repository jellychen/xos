"""Check tensor degree reductions, homogeneous residuals and independent geometry bounds."""

import argparse
from collections import Counter, defaultdict
import json
import math
from pathlib import Path
import random
import runpy
import statistics
import struct
import subprocess
import tempfile

REMOVAL = runpy.run_path(str(Path(__file__).with_name('smlib-tensor-removal.py')))
EDIT = REMOVAL['EDIT']
SHARED = REMOVAL['SHARED']
HEADER = struct.Struct('=6Id')
MODES = ('once_u', 'once_v', 'alternating')


def cases(args):
    """Vary degrees, weights, repeated breaks and tolerances independently."""
    if args.boundaries:
        for i in range(args.count):
            height = math.ldexp(1.+i/args.count,i%29-14)
            axis = i%2
            x,y = [0.]*3+[1.]*3, [0.,0.,1.,1.]
            net = [(float(k),float(j),height if k==1 else 0.,1.) for j in range(2) for k in range(3)]
            if axis:
                net = [net[j+3*k] for j in range(3) for k in range(2)]
            source = (1,2,y,x,net) if axis else (2,1,x,y,net)
            for target in (0.,height*.5,math.inf):
                tol = math.nextafter(height*.5,target)
                yield source,axis,tol,tol>=height*.5
        return
    rng = random.Random(args.seed)
    for i in range(args.count):
        p = 1+i%(5 if args.modeling else 16)
        q = rng.randint(1,5 if args.modeling else 8)
        if (i//16)%2:
            p,q = q,p
        u = REMOVAL['space'](rng,p,rng.randint(0,4),args.stress)
        v = REMOVAL['space'](rng,q,rng.randint(0,4),args.stress)
        width,height = len(u)-p-1,len(v)-q-1
        net = []
        weighted = rng.getrandbits(1)
        for j in range(height):
            for k in range(width):
                w = rng.uniform(.25,3.) if weighted else 1.
                if i%13==0:
                    net.append((1.,-2.,0.,1.))
                elif i%13==1:
                    net.append((u[k+1],v[j+1],0.,1.))
                elif i%13==2:
                    net.append((k*w,j*w,k*j*w,2.*w))
                else:
                    net.append((w*k/width,w*j/height,rng.uniform(-2.,2.)*w,w))
        source = p,q,u,v,net
        tol = (0.,1.e-9,.1,.75,2.,5.,35.,1.e10)[(i//3)%8]
        for mode in range(3):
            expected = True if mode==2 else False if source[mode]==1 else None
            yield source,mode,tol,expected


def generate(path,args):
    last = None
    with path.open('wb') as f:
        for source,mode,tol,_ in cases(args):
            p,q,u,v,net = source
            if source is not last:
                payload = SHARED['pack'](u+v)+b''.join(EDIT['POLE'].pack(*h) for h in net)
                last = source
            f.write(HEADER.pack(p,q,len(u),len(v),int(mode==1),int(mode==2),tol))
            f.write(payload)


def geometry(source,result,mode,tol,stats):
    changes = [source[k]-result[k] for k in range(2)]
    if min(changes)<0 or (mode<2 and (changes[mode]!=1 or changes[1-mode])):
        raise ValueError('invalid degree change')
    for k,n in enumerate(changes):
        before = Counter(source[k+2])
        before.subtract({t:n for t in before})
        if result[k+2]!=sorted(before.elements()):
            raise ValueError('invalid knot multiplicity')
    w,h = len(source[2])-source[0]-1,len(result[2])-result[0]-1
    ends = [(0,0),(-1,-1),(w-1,h-1),(-w,-h)]
    if any(source[4][i]!=result[4][j] for i,j in ends):
        raise ValueError('changed tensor corner')
    if source==result:
        stats['unchanged'] += 1
        return 0.
    if not any(changes):
        raise ValueError('control changes without reduction')
    if all(changes):
        stats['both'] += 1
    stats['steps'] += sum(changes)
    if min(h[3] for h in result[4])<=0.:
        stats['nonpositive'] += 1
    def stations(knots):
        breaks = sorted(set(knots))
        return breaks+[(x+y)*.5 for x,y in zip(breaks,breaks[1:])]
    peak = 0.
    for x in stations(source[2]):
        for y in stations(source[3]):
            a,b = EDIT['point'](source,x,y),EDIT['point'](result,x,y)
            stats['samples'] += 1
            if b is None or not all(math.isfinite(z) for z in b):
                stats['singular'] += 1
                return peak
            peak = max(peak,math.dist(a,b))
    if peak>tol:
        stats['over_budget'] += 1
        if not tol:
            stats['zero_budget_miss'] += 1
    return peak


def read(f,mode):
    error = f.read(8) if mode<2 else b''
    record,result = EDIT['read'](f)
    return error,record,result


def compare(args,native,reference,checked):
    groups = defaultdict(Counter)
    differences,failures,worst = [],[],{}
    with native.open('rb') as left,reference.open('rb') as right,checked.open('rb') as guard:
        for index,(source,mode,tol,expected) in enumerate(cases(args)):
            name = MODES[mode]
            c = groups[name]
            c['calls'] += 1
            a,x,result = read(left,mode)
            b,y,_ = read(right,mode)
            z,safe = EDIT['read'](guard)
            if a!=b or x!=y:
                c['different'] += 1
                if a!=b:
                    c['different_residual'] += 1
                if x!=y:
                    c['different_net'] += 1
                if len(differences)<24:
                    differences.append(index)
            if expected is not None and bool(result)!=expected:
                c['unexpected_status'] += 1
            if args.boundaries and struct.unpack('=d',a)[0]!=source[4][1 if mode==0 else 2][2]*.5:
                c['wrong_boundary_error'] += 1
            if not result:
                if safe:
                    raise ValueError('accepted an absent candidate')
                c['rejected'] += 1
                continue
            if safe:
                if x!=z:
                    raise ValueError('verification changed the native result')
                c['certified'] += 1
                if result!=source:
                    c['certified_changes'] += 1
            elif result==source:
                raise ValueError('unchanged input rejected')
            before = c['nonpositive']+c['over_budget']+c['singular']
            peak = geometry(source,result,mode,tol,c)
            if before!=c['nonpositive']+c['over_budget']+c['singular']:
                if safe:
                    raise ValueError(('certified invalid reduction',index,peak,tol))
                c['shape_failed'] += 1
                if len(failures)<24:
                    failures.append(index)
            if name not in worst or peak>worst[name]['distance']:
                worst[name] = dict(index=index,distance=peak,tolerance=tol)
        if any(f.read(1) for f in (left,right,guard)):
            raise ValueError('trailing output')
    return dict(groups=groups,worst=worst,different_examples=differences,shape_examples=failures)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('native',type=Path)
    parser.add_argument('reference',type=Path)
    parser.add_argument('report',type=Path)
    parser.add_argument('--count',type=int,default=1024)
    parser.add_argument('--seed',type=int,default=30217)
    parser.add_argument('--runs',type=int,default=1)
    kind = parser.add_mutually_exclusive_group()
    for name in ['stress','modeling','boundaries']:
        kind.add_argument('--'+name,action='store_true')
    args = parser.parse_args()
    if min(args.count,args.runs)<1:
        parser.error('expected positive counts')
    digest = SHARED['digest']
    with tempfile.TemporaryDirectory() as root:
        src,native,reference,checked = [Path(root)/k for k in ['input','native','reference','checked']]
        generate(src,args)
        timing = dict(native=[],reference=[])
        for i in range(args.runs):
            jobs = [('native',args.native,native),('reference',args.reference,reference)]
            for name,exe,dest in (reversed(jobs) if i%2 else jobs):
                timing[name].append(int(subprocess.check_output([exe,src,dest,'--reduce'],timeout=90))/1.e6)
            hashes = digest(native),digest(reference)
            if i and hashes!=expected:
                raise ValueError('unstable result')
            expected = hashes
        subprocess.check_output([args.native,src,checked,'--reduce-checked'],timeout=180)
        report = compare(args,native,reference,checked)
        report.update(seed=args.seed,count=args.count,stress=args.stress,boundaries=args.boundaries,
                      modeling=args.modeling,reference=SHARED['REFERENCE'],input_sha256=digest(src),
                      native_sha256=hashes[0],reference_sha256=hashes[1],checked_sha256=digest(checked))
        if args.runs>1:
            report.update(milliseconds=timing,median_ms={k:statistics.median(v[1:]) for k,v in timing.items()})
        args.report.write_text(json.dumps(report,indent=2,allow_nan=False)+'\n')
        total = sum(report['groups'].values(),Counter())
        print(total,report.get('median_ms'),report['different_examples'])
        if any(total[k] for k in ['different','shape_failed','unexpected_status','wrong_boundary_error']):
            raise SystemExit(1)


if __name__=='__main__':
    main()
