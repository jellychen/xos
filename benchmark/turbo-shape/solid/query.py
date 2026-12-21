"""World-space comparisons of prepared SolidCore and Solid body queries."""

import argparse
from collections import Counter, defaultdict, deque
from concurrent.futures import ThreadPoolExecutor
from itertools import islice
import json
from math import cos, dist, hypot, isfinite, sin, sqrt
from pathlib import Path
from random import Random
from statistics import median
import subprocess


SEED = 930117
TOL = 1.e-7
SHAPES = ['box', 'cylinder', 'frustum', 'notched_hole']


def fixtures(count):
    rng = Random(SEED)
    for i in range(count):
        k, mode = i % 4, (i//4) % 12
        x, y, z = [rng.uniform(2., 16.) for _ in range(3)]
        if k == 1:
            y = x
        elif k == 2:
            y = x*rng.uniform(.28, .87)
        planar = k in (0, 3)
        m = max(x, y, z)
        def location():
            if planar:
                return [x*rng.uniform(-.12, 1.12), y*rng.uniform(-.12, 1.12), z*rng.uniform(-.2, 1.2)]
            return [x*rng.uniform(-1.2, 1.2), x*rng.uniform(-1.2, 1.2), z*rng.uniform(-.2, 1.2)]
        p = location()
        r = rng.uniform(.01, .6)*m
        a = rng.uniform(.08, 3.)
        t = [.05*x, .71*y, z] if planar else [.52*y*cos(a), .52*y*sin(a), z]
        if mode == 1:
            p = t
        if mode == 2:
            p = [.25*x, .25*y, .5*z] if planar else [.15*x, .1*x, .5*z]
        o, d = location(), [rng.uniform(-1., 1.) for _ in range(3)]
        if mode < 4:
            o[2] = 2.*m
            if mode == 2:
                o[:2] = p[:2]
            d = [0., 0., -3.]
        elif mode < 8:
            o[0] = -2.*m
            if mode == 4:
                o[1:] = [.25*y,.3*z]
            d = [2., 0., 0.]
        else:
            o[2] = 1.5*m
            if mode == 9:
                d = [u-v for u,v in zip(t,o)]
        reach = rng.uniform(.1, 2.9)*m if mode in (3,6,11) else 8.*m
        row = [i, k, x, y, z, *o, *d, reach, *p, r, *t]
        yield row, (' '.join(map(str,row))+'\n').encode()


def run(exe, batch, timing=False):
    result = subprocess.run([exe, '--query-time' if timing else '--query-trial'],
                            input=b''.join(row for _,row in batch), capture_output=True)
    if result.returncode:
        raise RuntimeError((batch[0][0],result.returncode,result.stderr.decode()[-1000:]))
    for (row,_), line in zip(batch, result.stdout.splitlines(), strict=True):
        fields = iter(map(float, line.split()))
        def take(n):
            return [next(fields) for _ in range(n)]
        i, setup, duration = take(3)
        assert i == row[0]
        unknown, n = take(2)
        answers = dict(ray=[unknown,n,*take(4*int(n))], ball_unknown=take(1), ball=take(4), faces=take(1),
                       point=take(3), normal=take(3), contains=take(1), votes=take(1),
                       material=take(1), lies=take(1), outward=take(3))
        n = next(fields)
        answers['probe_hits'] = [n,*take(int(n))]
        if row[1] in (0,3):
            answers.update(sharp=take(1), near=take(1), midpoint=take(3), length=take(1),
                           adjacent=take(1), samples=take(2), distance=take(1))
        answers.update(domain_area=take(1), sample=take(2), intervals=take(2), boundary=take(1))
        if list(fields) or not all(isfinite(v) for values in answers.values() for v in values):
            raise ValueError(('unread or nonfinite result',i))
        yield answers,setup,duration


def clamp(t,a,b):
    return max(a,min(b,t))


def analytic(row):
    _,k,x,y,z,*params = row
    o,d,reach,p,r,t = params[:3],params[3:6],params[6],params[7:10],params[10],params[11:]
    d = [v/hypot(*d) for v in d]
    planar = k in (0,3)
    rings = [[(0.,0.),(x,0.),(x,y),(0.,y)]]
    if k==3:
        rings=[[(0.,0.),(x,0.),(x,.5*y),(.6*x,.5*y),(.6*x,y),(0.,y)],
               [(.1*x,.1*y),(.1*x,.4*y),(.4*x,.4*y),(.4*x,.1*y)]]
    def inside(a,b,h):
        if not planar:
            return hypot(a,b)<=x+(y-x)*h/z
        if not (0<=a<=x and 0<=b<=y):
            return False
        return k==0 or ((a<=.6*x or b<=.5*y) and not (.1*x<a<.4*x and .1*y<b<.4*y))
    def at(s):
        return [a+s*b for a,b in zip(o,d)]
    hits, feet, edges = [], [], []
    for h in (0.,z):
        if d[2]:
            s = (h-o[2])/d[2]
            if inside(*at(s)[:2],h):
                hits.append(s)
        if inside(*p[:2],h):
            feet.append([*p[:2],h])
    if planar:
        for ring in rings:
            for a,b in zip(ring,ring[1:]+ring[:1]):
                axis = int(a[1]==b[1])
                lo,hi = sorted((a[1-axis],b[1-axis]))
                if d[axis]:
                    s=(a[axis]-o[axis])/d[axis]
                    q=at(s)
                    if lo<=q[1-axis]<=hi and 0<=q[2]<=z:
                        hits.append(s)
                foot=[a[0],a[1],clamp(p[2],0.,z)]
                foot[1-axis]=clamp(p[1-axis],lo,hi)
                feet.append(foot)
                edges.extend([[*foot[:2],0.],[*foot[:2],z]])
                if ring is rings[0] and a!=(.6*x,.5*y):
                    edges.append([*a,foot[2]])
    else:
        slope=(y-x)/z
        a=d[0]**2+d[1]**2-(slope*d[2])**2
        b=2.*(d[0]*o[0]+d[1]*o[1]-(x+slope*o[2])*slope*d[2])
        c=o[0]**2+o[1]**2-(x+slope*o[2])**2
        disc=b*b-4.*a*c
        if a and disc>=0.:
            for s in ((-b-sqrt(disc))/(2.*a),(-b+sqrt(disc))/(2.*a)):
                if 0.<=at(s)[2]<=z:
                    hits.append(s)
        rho=hypot(*p[:2])
        h=clamp((p[2]*z+(rho-x)*(y-x))/(z*z+(y-x)**2),0.,1.)
        factor=(x+(y-x)*h)/rho
        feet.append([p[0]*factor,p[1]*factor,h*z])
    hits=sorted(s for s in hits if TOL<s<=reach)
    nearest=min(feet,key=lambda q:dist(q,p))
    gap=dist(nearest,p)
    material=-1 if gap<=TOL else int(0.<p[2]<z and inside(*p))
    result=dict(ray=[0,len(hits),*(v for s in hits for v in [s,*at(s)])],
                ball_unknown=[0], ball=[gap,*nearest] if gap<r else [-1,0,0,0], faces=[1], point=t,
                normal=[0,0,1], contains=[1], votes=[1], material=[material], lies=[1],
                outward=[0,0,1], probe_hits=[len(hits),*hits])
    if planar:
        result.update(sharp=[len(edges)], near=[int(min(dist(q,p) for q in edges)<=r)],
                      midpoint=[.5*x,0.,0.], length=[x], adjacent=[2], samples=[2,x],
                      distance=[dist(p,[clamp(p[0],0.,x),0.,0.])])
    result.update(domain_area=[x*y if planar else 4.*y*y], sample=[1,z], boundary=[1],
                  intervals=[2 if k==3 else 1, (.7 if k==3 else 1.) if planar else sqrt(.75)])
    return result, feet


def close(a,b):
    return len(a)==len(b) and all(abs(x-y)<=1.e-8*max(1.,abs(x),abs(y)) for x,y in zip(a,b))

def replay(args):
    """Bound the number of reference processes and retain the original row order."""
    source=fixtures(args.count)
    def process(batch):
        candidate=list(run(args.candidate,batch))
        reference=list(run(args.reference,batch)) if args.reference!='-' else candidate
        return batch,reference,candidate
    with ThreadPoolExecutor(max_workers=args.jobs) as pool:
        pending=deque()
        while batch:=list(islice(source,256)):
            pending.append(pool.submit(process,batch))
            if len(pending)>=args.jobs:
                yield pending.popleft().result()
        while pending:
            yield pending.popleft().result()


def alternate(row,feet,actual,target):
    """Require a true equidistant foot on an independently constructed boundary feature."""
    gap,*p=actual
    return (target[0]>=0. and close([gap],[target[0]]) and close([dist(p,row[12:15])],[gap])
            and any(close(p,q) and close([dist(q,row[12:15])],[gap]) for q in feet))


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('reference')
    parser.add_argument('candidate')
    parser.add_argument('report',type=Path)
    parser.add_argument('--count',type=int,default=1024)
    parser.add_argument('--inputs',type=Path)
    parser.add_argument('--timings',type=Path)
    parser.add_argument('--jobs', type=int, default=1, choices=range(1,9))
    args=parser.parse_args()
    if args.count<4:
        parser.error('at least four shapes are required')
    if args.inputs:
        args.inputs.write_bytes(b'')
    differences,examples=defaultdict(Counter),defaultdict(list)
    count=Counter()
    selected=defaultdict(list)
    ties=defaultdict(Counter)
    other=defaultdict(Counter)
    for batch,reference,candidate in replay(args):
        if args.inputs:
            with args.inputs.open('ab') as f:
                f.writelines(line for _,line in batch)
        for item,(a,_,_),(b,_,_) in zip(batch,reference,candidate,strict=True):
            row=item[0]
            shape=SHAPES[row[1]]
            expected,feet=analytic(row)
            assert expected.keys()==a.keys()==b.keys()
            for field,target in expected.items():
                count[field]+=1
                for name,left,right in [('solid',b[field],target),('rust',a[field],target),('pair',b[field],a[field])]:
                    if name!='solid' and args.reference=='-':
                        continue
                    if not close(left,right):
                        key=name+'/'+field
                        differences[key][shape]+=1
                        if field=='ball' and alternate(row,feet,left,target) and alternate(row,feet,right,target):
                            ties[key][shape]+=1
                        elif field=='ball':
                            status='partial' if a['ball_unknown'][0] else 'complete'
                            other[key+'/'+status][shape]+=1
                        if len(examples[key])<4:
                            examples[key].append(dict(input=row,expected=target,rust=a[field],solid=b[field]))
            if close(a['ray'],b['ray']) and close(a['ray'],expected['ray']) and a['ray'][1] and len(selected[shape])<96:
                selected[shape].append(item)
    report=dict(seed=SEED,count=args.count,checks=count,differences=differences,equidistant=ties,other_feet=other,examples=examples)
    args.report.write_text(json.dumps(report,indent=2,allow_nan=False)+'\n')
    print(args.count,dict(differences),flush=True)
    if args.timings and args.reference!='-':
        times={}
        for shape,batch in selected.items():
            programs=dict(rust=args.reference,solid=args.candidate)
            ns=defaultdict(list)
            for i in range(6):
                for name in list(programs) if i%2 else list(programs)[::-1]:
                    results=list(run(programs[name],batch,True))
                    for (row,_),(answers,_,_) in zip(batch,results,strict=True):
                        if not close(answers['ray'],analytic(row)[0]['ray']):
                            raise ValueError('unmatched timed ray')
                    if i:
                        ns[name].append(sum(x[2] for x in results)/(64*len(results)))
                        ns[name+'_setup'].append(sum(x[1] for x in results)/len(results))
            times[shape]=dict(cases=len(batch),rounds_ns=ns,median_ns={k:median(v) for k,v in ns.items()})
            print(shape,times[shape]['median_ns'])
        args.timings.write_text(json.dumps(times,indent=2)+'\n')
    if differences:
        raise SystemExit(1)


if __name__=='__main__':
    main()
