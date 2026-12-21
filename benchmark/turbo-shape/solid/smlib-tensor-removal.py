"""Differential and independent geometry checks for tensor knot removal."""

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

EDIT = runpy.run_path(str(Path(__file__).with_name('smlib-elevation.py')))
SHARED = EDIT['SHARED']
EXTRA = struct.Struct('=dId')
NAMES = ('error_u','error_v','single_u','single_v','global_u','global_v','global_uv')


def space(rng,p,n,stress):
    low,high = (0.,1.) if stress else rng.choice([(0.,1.),(-3.,4.),(5.,5.25)])
    if stress:
        v = 2.**(-rng.choice([9,22,32,41,14]))
        middle = [v,.5,1.-v]
    else:
        middle = [low+(high-low)*t/1024 for t in sorted(rng.sample(range(1,1024),n))]
    u = [low]*(p+1)
    for t in middle:
        u.extend([t]*rng.choice([1,p,rng.randint(1,p)]))
    return u+[high]*(p+1)


def cases(args):
    rng = random.Random(args.seed)
    for i in range(args.count):
        if args.partial:
            axis = i%2
            u,v = [0.,0.,0.,.5,1.,1.,1.],[0.,0.,1.,1.]
            h = math.ldexp(1.+i/args.count,i%13-6)
            net = [(x*h,y*h,(h*(4. if y else .125)) if j==1 else 0.,1.)
                   for y in range(2) for j,x in enumerate([0.,.5,1.5,2.])]
            if axis:
                net = [net[j+4*k] for j in range(4) for k in range(2)]
            source = (1,2,v,u,net) if axis else (2,1,u,v,net)
            yield source,axis,1,.5,1,.3*h
            continue
        p = 1+i%(5 if args.modeling else 16)
        q = 1+rng.randrange(5 if args.modeling else 8)
        if i%2:
            p,q = q,p
        u = space(rng,p,rng.randint(0,4),args.stress)
        v = space(rng,q,rng.randint(0,4),args.stress)
        width,height = len(u)-p-1,len(v)-q-1
        weighted = rng.getrandbits(1)
        net = []
        for j in range(height):
            for k in range(width):
                w = rng.uniform(.15,3.) if weighted else 1.
                z = rng.uniform(-2.,2.)
                if i%11==0:
                    net.append((1.,-2.,0.,1.))
                elif i%11==1:
                    net.append((u[k+1],v[j+1],0.,1.))
                else:
                    net.append((w*k/width,w*j/height,z*w,w))
        source = p,q,u,v,net
        tolerance = (0.,1.e-9,.1,.75,2.,5.,35.,1.e10)[(i//3)%8]
        for axis,knots,d in [(0,u,p),(1,v,q)]:
            t = rng.choice(knots[d+1:-d-1] or [(knots[0]+knots[-1])*.5])
            if i%47 in (1,2):
                t = knots[0] if i%47==1 else knots[-1]
            copies = (1,2,d,2*d,1,0)[(i//5)%6]
            yield source,axis,0,t,0,tolerance
            yield source,axis,1,t,copies,tolerance
            yield source,axis,2,0.,0,tolerance
        yield source,2,2,0.,0,tolerance


def isolate_timeouts(args,root):
    """Run each stress UV sweep separately so a stalled native sentinel cannot hang a batch."""
    single,raw,checked,ref = [root/name for name in ['single','raw','safety','ref']]
    stalls = {}
    for index,(source,axis,op,t,copies,tol) in enumerate(cases(args)):
        if axis!=2:
            continue
        p,q,u,v,net = source
        single.write_bytes(EDIT['HEADER'].pack(p,q,len(u),len(v),axis,op)+EXTRA.pack(t,copies,tol)+
                           SHARED['pack'](u+v)+b''.join(EDIT['POLE'].pack(*h) for h in net))
        try:
            subprocess.check_output([args.reference,single,ref,'--remove'],timeout=1.)
        except subprocess.TimeoutExpired:
            subprocess.check_output([args.native,single,raw,'--remove'],timeout=1.)
            subprocess.check_output([args.native,single,checked,'--remove-checked'],timeout=1.)
            if raw.read_bytes()!=bytes(20) or checked.read_bytes()!=bytes(21):
                raise ValueError(('unexpected output for stalled reference',index))
            stalls[index] = SHARED['digest'](single)
    return stalls


def generate(path,args,stalls):
    with path.open('wb') as f:
        saved = None
        for index,(source,axis,op,t,copies,tolerance) in enumerate(cases(args)):
            if index in stalls:
                continue
            p,q,u,v,net = source
            if saved is not source:
                payload = SHARED['pack'](u+v)+b''.join(EDIT['POLE'].pack(*h) for h in net)
                saved = source
            f.write(EDIT['HEADER'].pack(p,q,len(u),len(v),axis,op))
            f.write(EXTRA.pack(t,copies,tolerance))
            f.write(payload)


def geometry(before,after,axis,op,t,copies,tol,removed,accepted,c):
    p,q,u,v,net = before
    if after[:2]!=(p,q) or min(h[3] for h in after[4])<=0.:
        raise ValueError('incorrect degrees or nonpositive weights')
    changes = []
    for j in range(2):
        a,b = Counter(before[2+j]),Counter(after[2+j])
        delta = a-b
        if b-a or (axis!=2 and j!=axis and delta):
            raise ValueError('unexpected knot edits')
        changes.append(sum(delta.values()))
        if op==1 and (any(x!=t for x in delta) or sum(delta.values())>copies):
            raise ValueError('wrong knot removed')
    if op==1 and sum(changes)!=removed:
        raise ValueError('inconsistent count')
    if after==before:
        c['unchanged'] += 1
        if not accepted:
            raise ValueError('unchanged input rejected')
        return 0.
    if not any(changes):
        c['partial_write'] += 1
        if accepted:
            raise ValueError('uncompacted write accepted')
    if all(changes):
        c['both'] += 1
    c['removed'] += sum(changes)
    w,h = len(u)-p-1,len(v)-q-1
    s,r = len(after[2])-p-1,len(after[3])-q-1
    for a,b in [(0,0),(w-1,s-1),(w*(h-1),s*(r-1)),(-1,-1)]:
        if net[a]!=after[4][b]:
            raise ValueError('corner changed')
    def stations(knots):
        x = sorted(set(knots))
        return x+[(a+b)*.5 for a,b in zip(x,x[1:])]
    peak = 0.
    for x in stations(u):
        for y in stations(v):
            d = math.dist(EDIT['point'](before,x,y),EDIT['point'](after,x,y))
            if not math.isfinite(d):
                raise ValueError('non-finite distance')
            peak = max(peak,d)
            c['samples'] += 1
    if peak>tol:
        c['over_budget'] += 1
        if accepted:
            raise ValueError(('certified violation',peak,tol))
    return peak


def compare(args,native,reference,safety,stalls):
    groups = defaultdict(Counter)
    differences,failures,worst = [],[],{}
    with native.open('rb') as left,reference.open('rb') as right,safety.open('rb') as checked:
        for index,(source,axis,op,t,copies,tol) in enumerate(cases(args)):
            name = NAMES[2*op+axis]
            c = groups[name]
            if index in stalls:
                c['reference_timeout'] += 1
                continue
            c['calls'] += 1
            if not op:
                a,b,z = (f.read(8) for f in (left,right,checked))
                if len(a)!=8 or a!=z:
                    raise ValueError('incorrect residual replay')
                if a!=b:
                    c['different'] += 1
                    differences.append(index)
                if struct.unpack('=d',a)[0]<0.:
                    c['missing'] += 1
                continue
            counts = [f.read(4) for f in (left,right,checked)]
            accepted = struct.unpack('=?',checked.read(1))[0]
            a,result = EDIT['read'](left)
            b,_ = EDIT['read'](right)
            z,_ = EDIT['read'](checked)
            if a!=z or counts[0]!=counts[2]:
                raise ValueError('verification changed output')
            if a!=b or counts[0]!=counts[1]:
                c['different'] += 1
                differences.append(index)
            if not result:
                c['rejected'] += 1
                if accepted:
                    raise ValueError('accepted missing candidate')
                if op!=1 or source[2+axis][0]<t<source[2+axis][-1]:
                    c['unexpected_status'] += 1
                continue
            if accepted:
                c['certified'] += 1
                if source!=result:
                    c['certified_changes'] += 1
            peak = geometry(source,result,axis,op,t,copies,tol,struct.unpack('=I',counts[0])[0],accepted,c)
            if peak>tol or (source!=result and source[2:4]==result[2:4]):
                failures.append(index)
            if name not in worst or peak>worst[name]['distance']:
                worst[name] = dict(index=index,distance=peak,tolerance=tol)
        if any(f.read(1) for f in (left,right,checked)):
            raise ValueError('trailing data')
    return dict(groups=groups,worst=worst,different_examples=differences[:24],shape_examples=failures[:24])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('native',type=Path)
    parser.add_argument('reference',type=Path)
    parser.add_argument('report',type=Path)
    parser.add_argument('--count',type=int,default=1024)
    parser.add_argument('--seed',type=int,default=30781)
    parser.add_argument('--runs',type=int,default=1)
    kind = parser.add_mutually_exclusive_group()
    for name in ['stress','modeling','partial']:
        kind.add_argument('--'+name,action='store_true')
    args = parser.parse_args()
    if min(args.count,args.runs)<1:
        parser.error('expected positive counts')
    digest = SHARED['digest']
    with tempfile.TemporaryDirectory() as root:
        src,native,reference,checked = [Path(root)/k for k in ['input','native','reference','checked']]
        stalls = isolate_timeouts(args,Path(root)) if args.stress else {}
        generate(src,args,stalls)
        timing = dict(native=[],reference=[])
        for i in range(args.runs):
            jobs = [('native',args.native,native),('reference',args.reference,reference)]
            for name,exe,dest in (reversed(jobs) if i%2 else jobs):
                timing[name].append(int(subprocess.check_output([exe,src,dest,'--remove'],timeout=60))/1.e6)
            hashes = digest(native),digest(reference)
            if i and hashes!=expected:
                raise ValueError('unstable result')
            expected = hashes
        subprocess.check_output([args.native,src,checked,'--remove-checked'])
        report = compare(args,native,reference,checked,stalls)
        report.update(timeouts=stalls,seed=args.seed,count=args.count,stress=args.stress,partial=args.partial,
                      modeling=args.modeling,reference=SHARED['REFERENCE'],input_sha256=digest(src),
                      native_sha256=hashes[0],reference_sha256=hashes[1],checked_sha256=digest(checked))
        if args.runs>1:
            report.update(milliseconds=timing,median_ms={k:statistics.median(v[1:]) for k,v in timing.items()})
        args.report.write_text(json.dumps(report,indent=2,allow_nan=False)+'\n')
        total = sum(report['groups'].values(),Counter())
        print(total,report.get('median_ms'),report['different_examples'])
        if any(total[k] for k in ['reference_timeout','different','partial_write','over_budget','unexpected_status']):
            raise SystemExit(1)


if __name__=='__main__':
    main()
