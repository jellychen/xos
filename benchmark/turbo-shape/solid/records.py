"""Compare the complete record stream with SolidCore and the ellipse nets with SMLib."""

import argparse
import hashlib
import json
import math
import random
import struct
import subprocess
from pathlib import Path

NAMES = "line2 arc2 cubic conic bezier line polyline circle ellipse nurbs planes cylinder_plane plane cylinder cone sphere torus tensor revolve reverse".split()


def cases(count, seed):
    rng = random.Random(seed)
    for i in range(count):
        k = i % len(NAMES)
        n = i // len(NAMES)
        x, y, z = (rng.uniform(-12., 12.) for _ in range(3))
        r, w = rng.uniform(2., 9.), rng.uniform(.4, 1.8)
        t, u, v = rng.random(), rng.random(), rng.random()
        lo, hi = sorted([rng.random(), rng.random()])
        if k in (1, 7, 8):
            lo = rng.uniform(-5., 5.)
            hi = lo + rng.uniform(.03, math.tau)
            if n % 8 == 0:
                lo, hi = 0., math.pi / 2 * (1 + (n // 8) % 4)
            if k == 1 and n % 2:
                lo, hi = hi, lo
        if k == 5:
            lo, hi, t = lo-2., hi+2., 6*t-3.
        if k == 6:
            lo, hi, t = lo*3., hi*3., (float(n%4) if n%5 == 0 else t*5-1.)
        if k == 9 and n % 5 == 0:
            lo, hi, t = 0., 1., float(n%2)
        if k in (5, 6, 7, 8, 9) and n % 13 == 7:
            lo, hi = hi, lo
        if k in (13, 14, 15, 16, 19):
            u *= math.tau
        if k in (13, 14):
            v = 1000*v - 500 if k == 13 else 3*v-1.
            t = .7*t-.35
        if k == 15:
            v = (v-.5)*math.pi
        if k in (16, 18):
            v *= math.tau
        if k == 8 and n % 28 < 9:
            angle = [.0000001,.000002,.0001,90.,91.,181.,271.,359.99001,359.9999999][n%28]
            x,y,z,r,w = 1.,2.,3.,4.,1.
            lo,hi = 0., math.radians(angle)
        yield (k,x,y,z,r,w,t,u,v,lo,hi)


def degrees(angle):
    value = math.degrees(angle)
    quarter = 90.*round(value/90.)
    return quarter if abs(value-quarter) <= 1e-9 else value


def canonical(row):
    lo,hi = row[-2:]
    shift = -math.tau if hi > math.tau else 0.
    return (*row[:-2], degrees(lo+shift), degrees(hi+shift))


def stream(rows):
    return "".join(" ".join(map(str,row))+"\n" for row in rows).encode()


def run(program, data):
    return subprocess.check_output([program],input=data,timeout=300)


def parse(data):
    return [list(map(float,line.split())) for line in data.splitlines()]

def compare(group, a, b, results, index):
    report = results.setdefault(group, dict(tested=0, bit_equal=0, max_absolute=0.,
                                            max_scaled=0., length_errors=0, value_errors=0))
    report["tested"] += 1
    if len(a) != len(b):
        report["length_errors"] += 1
        report.setdefault("first_error",index)
        return
    if not a or not all(map(math.isfinite,a+b)):
        raise ValueError((group,index,"missing or non-finite output"))
    bits = struct.Struct(f"{len(a)}d")
    report["bit_equal"] += int(bits.pack(*a) == bits.pack(*b))
    absolute = max(abs(x-y) for x,y in zip(a,b))
    scaled = max(abs(x-y)/max(1.,abs(y)) for x,y in zip(a,b))
    report["max_absolute"] = max(absolute,report["max_absolute"])
    report["max_scaled"] = max(scaled,report["max_scaled"])
    if scaled > 1e-10:
        report["value_errors"] += 1
        report.setdefault("first_error",index)


def independent(i,row,values,stats):
    k,x,y,z,r,w,t,u,v,lo,hi = row
    def check(condition, name):
        if not condition:
            raise ValueError((i,name,row,values))
        stats[name] = stats.get(name,0)+1

    if k < 5:
        count = max(1,math.ceil(abs(hi-lo)/(math.pi/2))) if k == 1 else 1
        degree = [1,2,3,2,4+int(t*6)][k]
        check(values[0] == count and len(values) == 1+count*(1+3*(degree+1)), "open_spans")
        if k == 1:
            for j in range(count):
                span = values[2+j*10:11+j*10]
                check(abs(math.dist(span[:2],[x,y])-r)<1e-11 and
                      abs(math.dist(span[-3:-1],[x,y])-r)<1e-11, "arc_endpoints")
                if j:
                    check(math.dist(span[:3],values[j*10-2:j*10+1])<1e-11,"arc_joins")
    elif k < 10:
        check(values[0] == values[4] == 1 and values[1:4] == values[5:8], "curve_jets")
        if lo >= hi:
            check(values[11:] == [0.], "reversed_refusals")
        elif k == 8:
            if hi == math.radians(359.99001):
                check(values[11:] == [0.], "off_conic_refusals")
                return
            check(values[11:14] == [1.,3.,2.], "quadratic_ellipses")
            n = int(values[14])
            poles = [values[15+4*j:19+4*j] for j in range(n)]
            for j in range(0,n-2,2):
                for f in (0.,.25,.5,.75,1.):
                    a,b,c,h = ((1-f)**2*a+2*f*(1-f)*b+f*f*c for a,b,c in zip(*poles[j:j+3]))
                    residual = ((a/h-x)/r)**2+((b/h-y)/w)**2-1.
                    check(abs(residual)<1e-10 and abs(c/h-z)<1e-10,"ellipse_points")
            if math.degrees(hi-lo) < 1e-6:
                check(n == 9 and poles[0] == poles[-1], "tiny_intervals_expanded_to_turn")
            else:
                for p,angle in ((poles[0],lo),(poles[-1],hi)):
                    check(math.dist(p[:3],[x+r*math.cos(angle),y+w*math.sin(angle),z])<1e-8,
                          "ellipse_endpoints")
        else:
            count = math.ceil(hi)-math.floor(lo) if k == 6 else 1
            check(values[11] == count,"trim_counts")
    elif k < 12:
        if k == 10 and t <= .1:
            check(values == [0.,0.,0.],"singular_leaders")
        else:
            check(len(values)==6 and values[0]==1 and values[-2:]==[0.,0.],"intersection_status")
            a,b,c = values[1:4]
            distance = abs(b-y) if k == 10 else abs(math.hypot(a-x,b-y)-r)
            check(abs(c-z)<1e-10 and distance<1e-10,"intersection_points")
    else:
        check(len(values)==65 and math.dist(values[6:9],values[9:12])<1e-10 and
              math.dist(values[6:9],values[18:21])<1e-10 and
              math.dist(values[12:15],values[33:36])<1e-10 and
              math.dist(values[15:18],values[21:24])<1e-10,"surface_jets")
        check(math.dist([u,v],values[-2:])<1e-9,"projection_roundtrips")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("native","rust","smlib","out"):
        parser.add_argument("--"+key, type=Path, required=True)
    parser.add_argument("--repeat", type=Path, action="append", default=[])
    parser.add_argument("--sanitized",type=Path)
    parser.add_argument("--count", type=int, default=10240)
    parser.add_argument("--seed", type=int, default=239255)
    parser.add_argument("--strict", action="store_true")
    args = parser.parse_args()
    if args.count < 20:
        parser.error("at least one input per family is required")
    rows = list(cases(args.count,args.seed))
    data = stream(rows)
    actual = run(args.native,data)
    for program in args.repeat:
        if run(program,data) != actual:
            raise ValueError(f"native replay differs: {program}")
    native = parse(actual)
    rust = parse(run(args.rust,data))
    results,stats = {},{}
    ellipses = []
    for i,(row,a,b) in enumerate(zip(rows,native,rust,strict=True)):
        compare(NAMES[row[0]],a,b,results,i)
        independent(i,row,a,stats)
        if row[0] == 8 and row[-1] > row[-2]:
            ellipses.append(i)
    reference = parse(run(args.smlib,stream(canonical(rows[i]) for i in ellipses)))
    for i,net in zip(ellipses,reference,strict=True):
        if native[i][11:] == [0.]:
            if net[0] != 1. or rust[i][11:] != [0.]:
                raise ValueError((i,"unexpected ellipse status"))
            stats["smlib_before_conic_guard"] = stats.get("smlib_before_conic_guard",0)+1
        else:
            compare("smlib_net",native[i][11:],net,results,i)
    sanitized = {}
    if args.sanitized:
        replay = parse(run(args.sanitized,data))
        for i,(row,a,b,expected) in enumerate(zip(rows,replay,native,rust,strict=True)):
            compare("native",a,b,sanitized,i)
            compare("rust",a,expected,sanitized,i)
            independent(i,row,a,{})
    report = dict(sanitized=sanitized,count=args.count,seed=args.seed,input_sha256=hashlib.sha256(data).hexdigest(),
                  native_sha256=hashlib.sha256(actual).hexdigest(),identical_replays=len(args.repeat),
                  comparisons=results,independent=stats)
    args.out.write_text(json.dumps(report,indent=2,sort_keys=True)+"\n")
    for key,s in results.items():
        print(key,s["tested"],s["bit_equal"],s["max_scaled"],s.get("first_error",""))
    if any(s["length_errors"] or s["value_errors"] or
           ((args.strict or key=="smlib_net") and s["bit_equal"]!=s["tested"])
           for key,s in {**results,**sanitized}.items()):
        raise SystemExit(1)


if __name__ == "__main__":
    main()
