"""Compare complete analytic frames and seven native samples per rational edge."""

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

REFERENCE = 'NVIDIA USD BRep 3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5'
KINDS = ('arc','closed','reverse','tilted','tiny','far','ellipse','perturbed','wavy',
         'piecewise','line','corner','stop','constant','quadratic','higher')
OUTPUT = struct.Struct('=68d')


def unit(v):
    n = math.hypot(*v)
    return tuple(x/n for x in v)


def cross(a,b):
    return tuple(a[i-2]*b[i-1]-a[i-1]*b[i-2] for i in range(3))


def curve(kind,rng):
    lo, hi = rng.choice([(0.,1.),(-7.,4.),(-0.25,0.8),(0.,360.)])
    degree = 2
    scale = rng.choice([0.,1.e-3,1.,100.]) if kind=='perturbed' else 1.
    breaks = []
    if kind in KINDS[:9]:
        segments = rng.randint(3,8)
        span = rng.uniform(.05,math.tau)
        if kind=='closed':
            span = math.tau
        if kind=='reverse':
            span = -span
        if kind=='tiny':
            span = 10.**rng.uniform(-8.,-2.)
        radius = 10.**rng.uniform(-2.,3.)
        yscale = 1. if kind!='ellipse' else rng.uniform(.15,.999)
        offset = 1.e10 if kind=='far' else 10.
        center = [rng.uniform(-offset,offset) for _ in range(3)]
        u,v = (1.,0.,0.),(0.,1.,0.)
        if kind in ('tilted','far','closed','perturbed','wavy'):
            u = unit(tuple(rng.uniform(-1,1) for _ in range(3)))
            v = unit(cross(u,(0.,1.,0.)))
        half = span/(2*segments)
        controls = []
        for i in range(2*segments+1):
            w = math.cos(half) if i%2 else 1.
            a = radius*math.cos(half*i)
            b = radius*math.sin(half*i)*yscale
            p = [w*c+x*a+y*b for c,x,y in zip(center,u,v)]
            if i==1 and kind=='perturbed':
                p[1] += radius*10.**rng.uniform(-14.,-5.)
            if i%2 and kind=='wavy':
                p[2] += (-1)**(i//2)*.001*radius
            controls.append((*p,w))
        if kind=='closed':
            controls[-1] = controls[0]
        breaks = [lo+(hi-lo)*i/segments for i in range(1,segments) for _ in range(2)]
    else:
        def pole():
            w = rng.choice((1.,1.,10.**rng.uniform(-2.,2.)))
            return (*(rng.uniform(-20.,20.)*w for _ in range(3)),w)
        if kind in ('line','corner'):
            degree = 1
        if kind=='higher':
            degree = rng.randint(3,16)
        n = degree+1
        if kind in ('corner','piecewise'):
            breaks = [(lo+hi)/2]*degree
            n += degree
        if kind in ('quadratic','higher'):
            breaks = sorted(rng.uniform(lo,hi) for _ in range(rng.randrange(8)))
            n += len(breaks)
        controls = [pole() for _ in range(n)]
        if kind=='constant':
            controls = [controls[0]]*n
        if kind=='stop':
            controls[1] = controls[0] if rng.randrange(2) else controls[-1]
        if kind=='corner':
            controls = [(0.,0.,0.,1.),(1.,0.,0.,1.),(1.,1.,0.,1.)]
    knots = [lo]*(degree+1)+breaks+[hi]*(degree+1)
    pivot = rng.choice(breaks) if breaks else (lo+hi)*.5
    params = (lo,math.nextafter(pivot,lo),pivot,math.nextafter(pivot,hi),
              rng.uniform(lo,hi),lo+.45*(hi-lo),hi)
    data = knots+[x for p in controls for x in p]+[scale,*params]
    return struct.pack('=II'+'d'*len(data),degree,len(controls),*data)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('native','smlib','report'):
        parser.add_argument(name,type=Path)
    parser.add_argument('--count',type=int,default=4096)
    parser.add_argument('--seed',type=int,default=57039)
    parser.add_argument('--timing',type=Path)
    args = parser.parse_args()
    if args.count<len(KINDS):
        parser.error('need all curve families')
    rng = random.Random(args.seed)
    programs = dict(native=args.native,smlib=args.smlib)
    hashes = {key:hashlib.sha256() for key in ('input',*programs)}
    families = {name:Counter() for name in KINDS}
    disagreements = Counter()
    examples = []
    def run(key):
        result = subprocess.run([programs[key]],input=source,capture_output=True,check=True,timeout=120)
        if len(result.stdout)!=len(batch)*OUTPUT.size:
            raise ValueError((key, len(result.stdout), result.stderr[:100]))
        return result.stdout, int(result.stderr.strip().splitlines()[-1])

    for first in range(0,args.count,4096):
        batch = [KINDS[i%len(KINDS)] for i in range(first,min(first+4096,args.count))]
        source = b''.join(curve(kind,rng) for kind in batch)
        hashes['input'].update(source)
        data = {}
        for key in programs:
            data[key],_ = run(key)
            hashes[key].update(data[key])
        for j,kind in enumerate(batch):
            start = j*OUTPUT.size
            a,b = (data[k][start:start+OUTPUT.size] for k in programs)
            fields = OUTPUT.unpack(b)
            families[kind].update(curves=1,circles=int(fields[0]),
                                  points=int(sum(fields[12::8])),tangents=int(sum(fields[16::8])))
            if a!=b:
                native = OUTPUT.unpack(a)
                fields_changed = [k for k in range(68) if a[k*8:k*8+8]!=b[k*8:k*8+8]]
                for key in set('circle' if k==0 else 'frame' if k<12 else
                               'point' if (k-12)%8<4 else 'tangent' for k in fields_changed):
                    disagreements[kind+'/'+key] += 1
                if len(examples)<8:
                    examples.append((first+j,kind,[(k,native[k],fields[k]) for k in fields_changed[:4]]))
        if first==0 and args.timing:
            times = {k:[] for k in programs}
            for i in range(10):
                for key in list(programs)[::1 if i%2==0 else -1]:
                    output,elapsed = run(key)
                    if output!=data[key]:
                        raise ValueError('non-reproducible output')
                    times[key].append(elapsed)
            medians = {k:statistics.median(t) for k,t in times.items()}
            timing = dict(curves=len(batch),rounds_ns=times,median_ns=medians,
                          ratio=medians['smlib']/medians['native'])
            args.timing.write_text(json.dumps(timing,indent=2)+'\n')
    totals = sum(families.values(),Counter())
    report = dict(reference=REFERENCE,count=args.count,seed=args.seed,groups=families,totals=totals,
                  differences=disagreements,examples=examples,
                  sha256={k:h.hexdigest() for k,h in hashes.items()})
    args.report.write_text(json.dumps(report,indent=2)+'\n')
    print(totals,disagreements)
    if disagreements:
        print(examples[:3])
        raise SystemExit(1)


if __name__=='__main__':
    main()
