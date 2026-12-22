"""Replay fixed-width DXF geometry records and independently verify support enclosures."""

import argparse
from collections import Counter
import hashlib
import json
import math
from pathlib import Path
import random
import struct
import subprocess
import sys

INPUT = struct.Struct("=10d")
OUTPUT = struct.Struct("=58d")
GROUPS = {
    "arc_fields_finite": (0,1), "distinct_degrees": (1,2), "finite_degrees": (2,3),
    "finite_span": (3,4), "axis_nonzero": (4,5), "collapsed_coordinate": (5,6),
    "ellipse_support": (6,7), "scale_value": (7,8), "scale_point": (8,10),
    "transform_anchor": (10,12), "scaled_positive": (12,14), "scaled_axis": (14,17),
    "transformed_point": (17,20), "union_bounds": (20,24), "supporting_circle": (24,29),
    "ellipse_bounds": (29,34), "point_bounds": (34,39), "bulge_arc": (39,45),
    "bulged_edge_points": (45,58),
}


def cases(count,seed):
    rng = random.Random(seed)
    tiny = math.ulp(0.)
    huge = sys.float_info.max
    for i in range(count):
        x,y,a,b = (rng.uniform(-500.,500.) for _ in range(4))
        r,ratio,scale = rng.uniform(.01,100.),rng.random(),rng.uniform(.01,15.)
        start,end = rng.uniform(-720.,720.),rng.uniform(-720.,720.)
        bulge = rng.uniform(-1.,1.)
        k = i % 24
        if k == 0:
            start,end = -huge,huge
        elif k == 1:
            start,end = 90.,450.
        elif k == 2:
            x,y,r = huge,-huge,huge
        elif k == 3:
            scale,x = .25,tiny
        elif k == 4:
            a,b,ratio = tiny,tiny,.25
        elif k == 5:
            a,b = 0.,0.
        elif k == 6:
            ratio = 1.0000000000000002
        elif k == 7:
            scale = huge
        elif k == 8:
            a,b = x,y
        elif k == 9:
            bulge = 0.
        elif k == 10:
            bulge = 1.1
        elif k in (11,12):
            x,y,a,b,bulge = -r,0.,r,0.,1. if k == 11 else -1.
        elif k == 13:
            x,y,a,b,ratio = 0.,0.,tiny,0.,1.
        elif k == 14:
            scale = -scale
        elif k == 15:
            r,ratio = -r,0.
        elif k == 16:
            bulge = tiny
        elif k == 17:
            a,b = huge,huge
        elif k == 18:
            x,a,scale = 1.+2.**-27,-1.,1.-2.**-27
        yield (x,y,a,b,r,ratio,scale,start,end,bulge)


def verify(index,row,values,stats):
    x,y,a,b,r,ratio,scale,_,_,bulge = row
    def check(key,condition):
        if not condition:
            raise ValueError((key,index,row,values))
        stats[key] += 1
    if values[24]:
        box = values[25:29]
        check("circle",box[0]<x-r and box[1]<y-r and box[2]>x+r and box[3]>y+r)
    if values[29]:
        left,bottom,right,top = values[30:34]
        dx,dy = math.hypot(a,b*ratio),math.hypot(b,a*ratio)
        check("ellipse",left<=x-dx and bottom<=y-dy and right>=x+dx and top>=y+dy)
    if values[34]:
        bounds = values[35:39]
        check("points",all(bounds[0]<=u<=bounds[2] and bounds[1]<=v<=bounds[3]
                           for u,v in [(x,y),(a,b),values[10:12]]))
    if index % 24 == 18:
        check("fused",values[10] == -2.**-54)
    if values[39]:
        cx,cy,radius,start,sweep = values[40:45]
        check("orientation",sweep*bulge>0 and abs(sweep)<=math.pi)
        for angle,u,v in ((start,x,y),(start+sweep,a,b)):
            error = math.dist([u,v],[cx+radius*math.cos(angle),cy+radius*math.sin(angle)])
            check("bulge_endpoints",error<=1.e-12*max(1.,abs(cx),abs(cy),radius))
    if values[45]:
        check("edge_points",2<=values[45]<=6 and values[46:50]==(x,y,a,b))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("native","rust","out"):
        parser.add_argument("--"+key,type=Path,required=True)
    parser.add_argument("--repeat",type=Path,action="append",default=[])
    parser.add_argument("--seed",type=int,default=621779)
    parser.add_argument("--count",type=int,default=100000)
    parser.add_argument("--strict",action="store_true")
    args = parser.parse_args()
    if args.count < 24:
        parser.error("at least 24 rows required")
    data = b"".join(INPUT.pack(*row) for row in cases(args.count,args.seed))
    def run(program):
        raw = subprocess.check_output([program],input=data,timeout=180)
        if len(raw)!=OUTPUT.size*args.count:
            raise ValueError("record count changed")
        return raw
    native,rust = run(args.native),run(args.rust)
    for program in args.repeat:
        if run(program)!=native:
            raise ValueError(f"native replay differs: {program}")
    results = {key:dict(tested=args.count,bit_equal=0,errors=0,max_scaled=0.) for key in GROUPS}
    stats = Counter()
    for i,(row,a,b) in enumerate(zip(INPUT.iter_unpack(data),OUTPUT.iter_unpack(native),
                                    OUTPUT.iter_unpack(rust),strict=True)):
        verify(i,row,a,stats)
        offset = i*OUTPUT.size
        for key,(lo,hi) in GROUPS.items():
            report = results[key]
            begin,end = offset+lo*8,offset+hi*8
            if native[begin:end]==rust[begin:end]:
                report["bit_equal"] += 1
                continue
            if key not in ("bulge_arc","bulged_edge_points") or a[lo]!=b[lo]:
                report["errors"] += 1
                report.setdefault("first_error",i)
                continue
            if not all(map(math.isfinite,a[lo:hi]+b[lo:hi])):
                raise ValueError((key,i,"invalid arc fields"))
            scaled = max(abs(u-v)/max(1.,abs(v)) for u,v in zip(a[lo:hi],b[lo:hi]))
            report["max_scaled"] = max(report["max_scaled"],scaled)
            if not math.isfinite(scaled) or scaled>1.e-10:
                report["errors"] += 1
                report.setdefault("first_error",i)
    output = dict(seed=args.seed,count=args.count,comparisons=results,independent=stats,
                  input_sha256=hashlib.sha256(data).hexdigest(),native_sha256=hashlib.sha256(native).hexdigest(),
                  identical_replays=len(args.repeat))
    args.out.write_text(json.dumps(output,sort_keys=True,indent=2)+"\n")
    for name,report in results.items():
        if report["bit_equal"]!=args.count:
            print(name,report)
    if any(s["errors"] or (args.strict and s["bit_equal"]!=args.count) for s in results.values()):
        raise SystemExit(1)


if __name__ == "__main__":
    main()
