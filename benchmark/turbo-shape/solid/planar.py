"""Compare directed face boundaries, support nets, moments and tessellated areas."""

import argparse
from collections import Counter
import hashlib
import json
import math
from pathlib import Path
import random
from statistics import median
import struct
import subprocess


def rect(x, y, w, h):
    return [(x, y), (x+w, y), (x+w, y+h), (x, y+h)]


def polygon(points):
    pairs = list(zip(points, points[1:] + points[:1]))
    cross = [a*d-b*c for (a,b), (c,d) in pairs]
    area = sum(cross)/2.
    center = [sum((a[k]+b[k])*s for (a,b), s in zip(pairs, cross))/(6.*area) for k in range(2)]
    return [[(*p, 1.), (*q, 1.)] for p,q in pairs], (area, *center)


def fixture(rng, i):
    kind = i % 10
    loops = [polygon(rect(0, 0, 24, 20))]
    nesting = [[0]]
    if kind in (1, 2, 3):
        loops.append(polygon(rect(1, 1, 16, 16)))
        nesting[0].append(1)
        if kind > 1:
            loops.append(polygon(rect(3, 4, 10, 11)))
            nesting.append([2])
        if kind == 3:
            loops.append(polygon(rect(4, 6, 6, 5)))
            nesting[1].append(3)
    if kind == 4:
        loops.extend([polygon(rect(1, 1, 5, 6)), polygon(rect(9, 3, 9, 9))])
        nesting[0] += [1, 2]
    if kind == 5:
        loops.append(polygon(rect(28, 2, 7, 8)))
        nesting.append([1])
    if kind == 6:
        loops = [polygon([(0,0), (15,0), (15,4), (6,4), (6,12), (0,12)])]
    if kind == 7:
        sides = rng.randrange(3, 20)
        loops = [polygon([(10*math.cos(math.tau*j/sides), 7*math.sin(math.tau*j/sides))
                          for j in range(sides)])]
    if kind == 8:
        w = math.sqrt(.5)
        circle = [(5,0), (0,5), (-5,0), (0,-5), (5,0)]
        loops = [([[(*a,1.),(a[0]+b[0],a[1]+b[1],w),(*b,1.)]
                    for a,b in zip(circle,circle[1:])], (25.*math.pi,0.,0.))]
    if kind == 9:
        # y = 8 - (x-4)^2/4 on [0,8], closed by a horizontal chord at y = 4.
        loops = [([[(0.,4.,1.), (8.,4.,1.)], [(8.,4.,1.), (4.,12.,1.), (0.,4.,1.)]],
                  (64./3.,4.,5.6))]
    scale = 2.**rng.randrange(-2, 4)
    offset = [rng.randrange(-64, 64) for _ in range(3)]
    axis = (i//10) % 4
    def place(x, y):
        p = [(x,y,0.), (0.,x,y), (y,0.,x), (.6*x,y,.8*x)][axis]
        return tuple(t+scale*v for t,v in zip(offset,p))
    rows = []
    for j,(edges,_) in enumerate(loops):
        for row in edges:
            if rng.randrange(2):
                row = row[::-1]
            rows.append((j,[(*place(x,y),w) for x,y,w in row]))
    rng.shuffle(rows)
    expected = {}
    for group in nesting:
        a,x,y = loops[group[0]][1]
        x *= a
        y *= a
        for hole in group[1:]:
            b,u,v = loops[hole][1]
            a -= b
            x -= b*u
            y -= b*v
        expected[tuple(sorted(k+1 for k,(j,_) in enumerate(rows) if j in group))] = (
            a*scale**2, place(x/a,y/a))
    return encode([row for _,row in rows]), expected


def encode(rows):
    return (str(len(rows))+"".join(" "+str(len(r)-1)+" "+" ".join(str(x) for p in r for x in p)
                                    for r in rows)+"\n").encode()


def invalid():
    p = [(x,y,0.,1.) for x,y in rect(0,0,4,4)]
    def ring(q):
        return list(zip(q,q[1:]+q[:1]))
    r = ring(p)
    return b"".join(map(encode, [[], r[:-1], r*2, r+[r[0]], [(p[0],p[0])]+r,
        ring([p[0],p[2],p[1],p[3]]), ring(p[:3]+[(0,4,1,1)]),
        r+ring([(x,y,0.,1.) for x,y in rect(2,2,4,4)]),
        r+ring([(x,y,0.,1.) for x,y in rect(0,1,1,1)]),
        r+ring([(x,y,0.,1.) for x,y in rect(1,4,1,1)]),
        ring([(0,0,0,1),(1,0,0,1),(2,0,0,1)]),
        r[:-1]+[(p[-1],(.001,0.,0.,1.))]]))


def run(program, data, *args):
    output = subprocess.check_output([program,*args],input=data,timeout=300).splitlines()
    if len(output) != data.count(b"\n"):
        raise ValueError((program,"row count"))
    return output


def parse(row, local=False):
    fields = iter(row.split())
    result = []
    for _ in range(int(next(fields))):
        net = tuple(float(next(fields)) for _ in range(12))
        loops = [tuple(int(next(fields)) for _ in range(int(next(fields))))
                 for _ in range(int(next(fields)))]
        result.append((net,loops))
    measures = [[float(next(fields)) for _ in range(5)] for _ in result] if local else []
    if next(fields,None) is not None:
        raise ValueError("unread data")
    return result,measures


def canonical(faces):
    def cycle(r):
        start = min(range(len(r)),key=lambda j:abs(r[j]))
        return r[start:]+r[:start]
    return sorted((cycle(loops[0]),sorted(map(cycle,loops[1:]))) for _,loops in faces)


def main():
    p = argparse.ArgumentParser(description=__doc__)
    for name in ("native","smlib","rust","output"):
        p.add_argument(name,type=Path)
    p.add_argument("--count",default=4096,type=int)
    p.add_argument("--seed",default=230517,type=int)
    p.add_argument("--rounds",default=0,type=int)
    p.add_argument("--replay",action="append",default=[],type=Path)
    args = p.parse_args()
    rng = random.Random(args.seed)
    cases = [fixture(rng,i) for i in range(args.count)]
    data = b"".join(row for row,_ in cases)
    bad = invalid()
    if run(args.native,bad) != [b"0"]*bad.count(b"\n"):
        raise ValueError("Accepted invalid input")
    subprocess.run([args.native,"--smoke"],check=True,stdout=subprocess.DEVNULL)
    programs = dict(native=args.native,smlib=args.smlib,rust=args.rust)
    outputs = {name:run(path,data) for name,path in programs.items()}
    for path in args.replay:
        if run(path,data)!=outputs["native"] or run(path,bad)!=[b"0"]*bad.count(b"\n"):
            raise ValueError((path,"different replay"))
        subprocess.run([path,"--smoke"],check=True,stdout=subprocess.DEVNULL)
    stats = Counter()
    errors = Counter()
    for i,(_,expected) in enumerate(cases):
        faces,measures = parse(outputs["native"][i],True)
        if len(faces)!=len(expected):
            raise ValueError((i,"face count",cases[i]))
        seen = set()
        for (_,loops),(area,x,y,z,mesh) in zip(faces,measures):
            key = tuple(sorted(abs(v) for loop in loops for v in loop))
            if key in seen or key not in expected:
                raise ValueError((i,"ownership",loops))
            seen.add(key)
            a,center = expected[key]
            for metric,value,limit in [
                ("relative_area",abs(area/a-1.),1.e-6),
                ("scaled_centroid",math.dist(center,(x,y,z))/math.sqrt(a),1.e-6),
                ("relative_mesh_area",abs(mesh/a-1.),.001)]:
                if not value<=limit:
                    raise ValueError((i,metric,value,area,center,(x,y,z),mesh))
                errors[metric] = max(errors[metric],value)
        stats["faces"] += len(faces)
        stats["edges"] += sum(map(len,expected))
        for name in ("smlib","rust"):
            other,_ = parse(outputs[name][i])
            if not other:
                stats[name+"_rejected"] += 1
                continue
            same = canonical(faces)==canonical(other)
            raw = [v for _,v in faces]==[v for _,v in other]
            delta = max(abs(x-y) for x,y in zip(faces[0][0],other[0][0]))
            exact = all(struct.pack("12d",*v)==struct.pack("12d",*faces[0][0]) for v,_ in other)
            stats[name+"_cycles_equal"] += same
            stats[name+"_raw_equal"] += raw and exact
            stats[name+"_support_bits_equal"] += exact
            errors[name+"_support"] = max(errors[name+"_support"],delta)
            if not same or (name=="smlib" and not (raw and exact)):
                raise ValueError((i,name,delta,faces,other))
    if stats["smlib_raw_equal"]!=len(cases) or stats["rust_cycles_equal"]!=len(cases):
        raise ValueError(("unmatched cases",stats))
    times = {}
    if args.rounds:
        part = b"".join(row for row,_ in cases[:512])
        for name,path in programs.items():
            runs = []
            for _ in range(args.rounds+1):
                pairs = [tuple(map(int,row.split())) for row in run(path,part,"--time")]
                if not all(ok for _,ok in pairs):
                    raise ValueError((name,"timing failures"))
                runs.append(sum(t for t,_ in pairs)/len(pairs))
            times[name] = median(runs[1:])
    report = dict(seed=args.seed,count=args.count,input_sha256=hashlib.sha256(data).hexdigest(),
                  result_sha256=hashlib.sha256(b"\n".join(outputs["native"])).hexdigest(),
                  identical_replays=len(args.replay),rejected_invalid=bad.count(b"\n"),stats=stats,errors=errors,
                  timing_rounds=args.rounds,mean_ns_median=times)
    print(json.dumps(report,indent=2))
    args.output.write_text(json.dumps(report,indent=2)+"\n")


if __name__ == "__main__":
    main()
