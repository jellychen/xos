"""Replay tensor control nets through SolidCore and native SmBSplineSurface."""

import argparse
import hashlib
import json
import math
from pathlib import Path
import random
import struct
import subprocess


def knots(count, degree):
    return [0.] * degree + [i/(count-degree) for i in range(count-degree+1)] + [1.] * degree


def make(index, rng):
    kind = index % 16
    nu, nv = rng.randrange(5,10), rng.randrange(5,11)
    p,q = rng.randrange(1,5),rng.randrange(1,5)
    if kind == 12:
        nu,nv,p,q = 4,64,1,1
    if kind == 13:
        nu,nv,p,q = 9,7,3,2
    if kind == 14:
        nu,nv,p,q = 8,9,3,2
    if kind == 1 and index//16 % 4 == 0:
        p,q = rng.randint(5,16),rng.randint(5,16)
        nu,nv = p+2,q+3
    if kind == 14 and index//16 % 3 == 0:
        nv = 67
    u,v = knots(nu,p),knots(nv,q)
    if kind == 7:
        u = list(range(-p,nu+1))
    if kind == 8:
        v = [float(i-q) for i in range(nv+q+1)]
        v[0] -= .125
    if kind == 9 and nu-p>2 and p>=2:
        u[p+1] = u[p+2]
    if kind == 10:
        u = [k*17.-5. for k in u]
        v = [k*3.+.5 for k in v]
    if kind == 13:
        u = [0.]*4+[.125,.25,.5,.75,.875]+[1.]*4
    origin = [rng.randint(-60,60)*.125 for _ in range(3)]
    tol = 0. if kind == 11 else 1.e-7
    if kind == 15:
        tol = rng.uniform(.03,2.)
    if kind == 15 and index//16%2:
        tol = .1
        u = [0.]*(p+1)+sorted(rng.uniform(.05,.95) for _ in range(nu-p-1))+[1.]*(p+1)
        v = [0.]*(q+1)+sorted(rng.uniform(.05,.95) for _ in range(nv-q-1))+[1.]*(q+1)
    rows = []
    for i in range(nu):
        row = []
        for j in range(nv):
            x,y,z = float(i),float(j),rng.uniform(-.3,.3)
            if kind in (2,3,4,14):
                x = i if i<2 else i-1
                z = 0.
                if i == 2:
                    if kind == 2:
                        x += .01 if j!=nv//2 else .21
                    elif kind == 3:
                        x += .02+.18*abs(2*j/(nv-1)-1.)
                    elif kind == 4:
                        x += .01*j
                    else:
                        x += ([0.,.001,.01,.16,.025,.027,.23,.05,.06][j] if nv==9 else rng.randrange(23)*.01)
            if kind in (10,13):
                x,y = sum(u[i+1:i+p+1])/p,sum(v[j+1:j+q+1])/q
                z = x*.25+y*.5
            if kind == 12:
                x,y,z = (1.e-4*j if i==0 else 2.*i),0.,0.
            w = rng.uniform(.3,1.8) if kind in (1,11) else 1.
            row.append([*(w*(c+d) for c,d in zip([x,y,z],origin)),w])
        rows.append(row)
    if kind == 0:
        rows[3][2] = rows[1][1].copy()
        rows[3][2][2] += .01
    if kind in (5,6):
        rows[-1] = rows[0].copy()
        if kind == 6:
            for row in rows:
                row[0] = rows[0][0]
                row[-1] = rows[0][0]
    if index//16%2 and kind in (2,3,4,5,6,14):
        rows = list(zip(*rows))
        nu,nv,p,q,u,v = nv,nu,q,p,v,u
    return [nu,nv,p,q,1.e-7,tol,*u,*v,*(c for row in rows for pt in row for c in pt)]


def encode(rows):
    return "".join(" ".join(map(str,row))+"\n" for row in rows).encode()


def run(program, data):
    return subprocess.check_output([program],input=data,timeout=180).splitlines()


def split(line):
    return [list(map(float,group.split())) for group in line.split(b"|")]


def identical(a,b):
    return len(a)==len(b) and struct.pack(f"={len(a)}d",*a)==struct.pack(f"={len(b)}d",*b)


def compare(results,key,i,a,b):
    result = results.setdefault(key,dict(tested=0,bit_equal=0,errors=0,max_absolute=0.))
    result["tested"] += 1
    if not a or not all(map(math.isfinite,a+b)):
        raise ValueError((key,i,"empty or nonfinite output"))
    if identical(a,b):
        result["bit_equal"] += 1
        return
    result.setdefault("first_difference",i)
    if len(a)!=len(b):
        result["errors"] += 1
        return
    delta = max(abs(x-y) for x,y in zip(a,b))
    result["max_absolute"] = max(result["max_absolute"],delta)
    if delta>1.e-10:
        result["errors"] += 1


def verify(i,row,groups,stats):
    nu,nv,p,q,eps,tol = row[:6]
    count = nu*nv
    poles,meta,near,creases,removal = groups
    def check(name,condition):
        if not condition:
            raise ValueError((name,i))
        stats[name] = stats.get(name,0)+1

    check("shape",poles[:2]==[nu,nv] and len(poles)==3+4*count)
    source = row[-4*count:]
    for j in range(0,len(source),4):
        x,y,z,w = source[j:j+4]
        check("euclidean_controls",identical(poles[3+j:7+j],[x/w,y/w,z/w,w]))
    k = 10+nu+nv+p+q+2
    ties = int(meta[k])
    k += 1
    tied = set()
    for _ in range(ties):
        size = int(meta[k])
        k += 1
        group = []
        for j in range(size):
            u,v = meta[k:k+2]
            k += 2
            group.append((u,v))
        check("tie_groups",size>=2 and sorted(set(group))==group and not tied.intersection(group))
        tied.update(group)
    check("metadata",k==len(meta))
    if i%16 in (5,6):
        check("seams",ties>0)
    if i%16==6:
        check("collapsed_sides",len(tied)==2*nu+2*nv-4)
    if i%16==7:
        check("periodic",meta[2]==1)
    if i%16==8:
        check("unclamped",meta[5+nu+p+1+1:5+nu+p+1+3]==[0,0])
    check("thresholds",near[1]==.05*near[0] and near[2]==.25*near[0])
    check("near_count",len(near)==5+9*near[4] and near[4]<=1000)
    if i%16==12:
        check("truncations",near[3:5]==[1,1000])
    if i%16==0:
        check("isolated_pair",near[4]==1 and near[5:9]==[1,1,3,2])
    if i%16==4:
        check("regular_fade",creases==[0.] and near[4]==0)
    if i%16 in (2,3,14):
        check("irregular_runs",creases[0]>=1)
    if i%16 in (1,7,8,11):
        check("knot_skips",removal[0]=={1:2,7:3,8:3,11:4}[i%16])
    if removal[0]==1:
        check("certificates",removal[1]*removal[2]<count and 0<=removal[3]<=tol)
        stats["surface_samples"] = stats.get("surface_samples",0)+49
    if i%16 in (10,13) and (nu,nv)==(p+1,q+1):
        check("minimal_planar",removal==[0.])
    elif i%16 in (10,13):
        check("planar_reductions",removal[0]==1 and removal[1:3]==[p+1,q+1])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("native","rust","smlib","out"):
        parser.add_argument("--"+key,type=Path,required=True)
    parser.add_argument("--repeat",type=Path,action="append",default=[])
    parser.add_argument("--count",type=int,default=8192)
    parser.add_argument("--seed",type=int,default=671627)
    args = parser.parse_args()
    if args.count<16:
        parser.error("at least 16 nets required")
    rng = random.Random(args.seed)
    results,stats = {},{}
    digest,output = hashlib.sha256(),hashlib.sha256()
    for start in range(0,args.count,512):
        rows = [make(i,rng) for i in range(start,min(start+512,args.count))]
        data = encode(rows)
        digest.update(data)
        native = run(args.native,data)
        output.update(b"\n".join(native)+b"\n")
        for program in args.repeat:
            if run(program,data)!=native:
                raise ValueError(("native replay differs",program,start))
        rust = run(args.rust,data)
        smlib = run(args.smlib,data)
        for i,(row,x,y,z) in enumerate(zip(rows,native,rust,smlib,strict=True),start):
            observed,expected = split(x),split(y)
            for key,a,b in zip(("points","metadata","near","creases","knots"),observed,expected,strict=True):
                compare(results,key,i,a,b)
            compare(results,"smlib",i,observed[0],split(z)[0])
            verify(i,row,observed,stats)
    report = dict(count=args.count,seed=args.seed,comparisons=results,independent=stats,
                  input_sha256=digest.hexdigest(),native_sha256=output.hexdigest(),
                  identical_replays=len(args.repeat))
    args.out.write_text(json.dumps(report,sort_keys=True,indent=2)+"\n")
    print(results)
    if any(s["bit_equal"]!=args.count or s["errors"] for s in results.values()):
        raise SystemExit(1)


if __name__=="__main__":
    main()
