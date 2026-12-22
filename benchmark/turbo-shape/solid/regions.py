"""Compare region queries with the pinned SolidCraft reference and analytic profiles."""

import argparse
from collections import Counter
from fractions import Fraction
import hashlib
import json
import math
from pathlib import Path
import random
import struct
import subprocess


def rect(x, y, w, h):
    return [(x, y), (x+w, y), (x+w, y+h), (x, y+h)]


def cases(count, seed):
    rng = random.Random(seed)
    for i in range(count):
        x, y, z = (rng.randrange(-64, 64) / 4 for _ in range(3))
        w, h, height = (rng.randrange(8, 80) / 2 for _ in range(3))
        kind = i % 12
        outer = rect(x, y, w, h)
        holes = []
        area = w*h
        if kind == 1:
            holes = rect(x+w/4, y+h/4, w/2, h/2)[::-1]
            area *= .75
        elif kind == 2:
            outer = outer[:2] + [(x+w, y+h/2), (x+w/2, y+h/2), (x+w/2, y+h), outer[-1]]
            area *= .75
        elif kind == 3:
            outer = outer[:3] + [(x+3*w/4, y+h), (x+3*w/4, y+h/4),
                                 (x+w/4, y+h/4), (x+w/4, y+h), outer[-1]]
            area *= .625
        elif kind == 4:
            outer = outer[:2] + [(x+w, y+h-.25), (x+w-.25, y+h), outer[-1]]
            area -= .03125
        elif kind == 5:
            outer = outer[:2] + outer[-1:]
            area *= .5
        n = 6-kind if 6 <= kind <= 9 else len(outer)
        radius = w/2
        points = [n, x, y, radius] if n <= 0 else [n, *(c for p in outer for c in p)]
        mode = (i//12 + kind) % 8
        other = [rect(x+w, y, w, h), rect(x+w, y+h, w, h), rect(x, y, w, h),
                 rect(x+w/2, y+h/2, w, h), rect(x+3*w/8, y+3*h/8, w/4, h/4),
                 rect(x-w/2, y-h/2, w/4, h/4), rect(x+w-.0001, y, w, h),
                 rect(x-w/4, y+h/8, 2*w, h/8)][mode]
        p = [outer[0], (x+w/2, y+h/2), (x+w/4, y+h/4), (x-1, y-1),
             (x+w/8, y+h/8), (x+w, y+h/2), (x+w/2, y), (x+w/2, y+3*h/4)][mode]
        dx, dy = (rng.randrange(-100, 100)/16 for _ in range(2))
        distance = rng.choice([-.125, .5, -1., -min(w,h)/2, .125, -2.])
        axis = (i//96 + mode + kind) % 8
        level = [z, z+height, z+height/2, z-1, z+height/4, z+height/2, z+height/2, z+height/2][axis]
        frame = [x, y, level, 1, 0, 0, 0, 1, 0]
        expected = area if axis <= 2 else 0. if axis == 3 else None
        if axis == 4:
            frame[6:] = [0,-1,0]
            expected = area
        elif axis == 5:
            frame = [x+w/2, y, z, 0, 1, 0, 0, 0, 1]
            expected = height*h*{1:.5, 2:1., 3:.25, 5:.5}.get(kind, 1.)
        elif axis == 6:
            frame = [x, y+3*h/4, z, 0, 0, 1, 1, 0, 0]
            expected = height*w*{1:1., 2:.5, 3:.5, 5:.25}.get(kind, 1.)
        elif axis == 7:
            frame = [x+w/2, y+h/2, level, .8, 0, -.6, 0, 1, 0]
        if axis in (0, 1) and kind in (10, 11):
            frame[2] += (1 if axis == 0 else -1)*1.e-7
        row = [*points, len(holes), *(c for pt in holes+other for c in pt),
               *p, dx, dy, distance, z, height, *frame]
        yield " ".join(map(str,row)), (n, kind, mode, axis, expected, p, dx, dy, outer, holes, frame, distance)


def parse(row):
    fields = [list(map(float, s.split())) for s in row.split("|")]
    result = dict(zip(["place", "reach", "projected", "overlap", "reverse"],
                      ([x] for x in fields[0]), strict=True))
    result["offset"] = fields[1]
    if len(fields) == 2:
        return result
    i = 3+int(fields[2][0])
    result["face_ids"] = [f[0] for f in fields[3:i]]
    result["on"] = [*fields[2], *(x for f in fields[3:i] for x in f[1:])]
    if len(fields) != i+2+fields[i][3]:
        raise ValueError("Incorrect parallel face count")
    result["parallel_order"] = [x for f in fields[i+1:-1] for x in f]
    ordered = sorted(fields[i+1:-1], key=lambda face: tuple(round(x, 9) for x in face))
    result["parallel"] = fields[i]+[x for f in ordered for x in f]
    result["section"] = fields[-1]
    return result


def cross(a, b):
    return a[0]*b[1]-a[1]*b[0]


def edges(ring):
    return zip(ring, ring[1:]+ring[:1])


def classify(ring, p):
    odd = False
    for a, b in edges(ring):
        u, v = (a[0]-p[0], a[1]-p[1]), (b[0]-p[0], b[1]-p[1])
        t = cross(u, v)
        if not t and u[0]*v[0] <= 0 and u[1]*v[1] <= 0:
            return 2
        if (u[1]>0) != (v[1]>0) and (t>0) == (b[1]>a[1]):
            odd = not odd
    return int(not odd)


def section_area(values):
    items = iter(values)
    area = 0.
    for _ in range(int(next(items))):
        for j in range(int(next(items))+1):
            points = [(next(items), next(items)) for _ in range(int(next(items)))]
            signed = sum(cross(a,b) for a,b in edges(points))/2
            if not (signed > 0 if not j else signed < 0):
                raise ValueError("Wrong winding or degenerate section")
            area += signed
    if next(items, None) is not None:
        raise ValueError("Unexpected section data")
    return area


def independent(row, native, stats):
    n, kind, mode, axis, expected, p, dx, dy, outer, hole, frame, distance = row
    if n <= 0:
        stats["curved_profiles"] += 1
        return
    stats["bodies"] += 1
    place = classify(outer, p)
    if place == 0 and hole:
        place = [1,0,2][classify(hole,p)]
    if native["place"] != [place]:
        stats["location_errors"] += 1
    direction = [Fraction(dx),Fraction(dy),Fraction(.75)]
    projected = [sum(a*Fraction(b) for a,b in zip(direction, axis)) for axis in (frame[3:6],frame[6:])]
    for name, (u,v) in (("reach",(dx,dy)), ("projected",projected)):
        low = min(Fraction(x-p[0])*u+Fraction(y-p[1])*v for x,y in outer)
        if not low-1.e-10 <= native[name][0] <= low:
            stats[name+"_errors"] += 1
    if kind in (0,1,10,11) and mode != 6:
        overlap = mode in (2,3,7) or (mode == 4 and not hole)
        stats["overlap_checks"] += 1
        if any(native[key] != [int(overlap)] for key in ("overlap","reverse")):
            stats["overlap_errors"] += 1
    if kind in (0,1,10,11):
        x,y = outer[0]
        w,h = outer[2][0]-x,outer[2][1]-y
        moved = rect(x-distance,y-distance,w+2*distance,h+2*distance)
        target = [4,*(q for a,b in edges(moved) for q in (1,*a,*b))]
        if min(w,h)+2*distance <= 0:
            target = []
        stats["offset_checks"] += 1
        if native["offset"] != target:
            stats["offset_errors"] += 1
    section = native["section"]
    if section == [-1.]:
        stats["section_refusals"] += 1
        if (axis,kind) not in ((5,2),(6,1)):
            stats["unexpected_refusals"] += 1
        return
    area = section_area(section)
    if expected is not None:
        stats["area_checks"] += 1
        if not math.isclose(area, expected, abs_tol=1.e-10, rel_tol=1.e-12):
            stats["area_errors"] += 1


def run(path, data):
    return subprocess.run([path], input=data, capture_output=True, text=True, check=True).stdout


def bits(values):
    return struct.pack(f"<{len(values)}d", *values)


def compare(name, actual, reference, report, index):
    stat = report.setdefault(name, Counter())
    stat["tested"] += 1
    if not all(map(math.isfinite, actual+reference)):
        raise ValueError("Nonfinite comparison")
    if bits(actual) == bits(reference):
        stat["bit_equal"] += 1
        return
    if actual == reference:
        stat["signed_zero_only"] += 1
        return
    if name == "parallel_order" and (len(actual) != len(reference) or
                                     any(abs(a-b)>1.e-10 for a,b in zip(actual,reference))):
        stat["different_order_or_geometry"] += 1
        return
    if name == "face_ids":
        stat["different_numbering"] += 1
        return
    if len(actual) != len(reference):
        stat["length_errors"] += 1
        stat.setdefault("first_error", index)
        return
    error = max(abs(a-b) for a,b in zip(actual,reference))
    stat["max_absolute"] = max(stat["max_absolute"],error)
    if error>1.e-10:
        stat["value_errors"] += 1
        stat.setdefault("first_error",index)
    else:
        stat["within_tolerance"] += 1


def box_case(row, native):
    n,kind,mode,axis,expected,p,dx,dy,outer,hole,frame,distance = row
    if kind not in (0,10,11) or axis in (0,1):
        return None
    x,y = outer[0]
    w,h = outer[2][0]-x,outer[2][1]-y
    return [x,y,w,h,frame,native["section"]]


def smlib_edges(values):
    if 4*values[0]+1 != len(values):
        raise ValueError("Unexpected native curve data")
    return [(values[i:i+2],values[i+2:i+4]) for i in range(1,len(values),4)]


def match_edges(section, reference):
    ring = list(zip(section[3::2], section[4::2]))
    if len(ring) != len(reference) or (ring and section[:3] != [1,0,len(ring)]):
        return [],[1.]
    a,b = [],[]
    for p,q in edges(ring):
        def error(candidate):
            return max(math.dist(p,candidate[0]), math.dist(q,candidate[1]))
        i, (s,t) = min(((i,pair) for i,e in enumerate(reference) for pair in (e,e[::-1])),
                       key=lambda item:error(item[1]))
        a.extend([*p,*q])
        b.extend([*s,*t])
        reference.pop(i)
    return a,b


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("native",type=Path)
    parser.add_argument("reference",type=Path)
    parser.add_argument("smlib",type=Path)
    parser.add_argument("--count",type=int,default=9216)
    parser.add_argument("--seed",type=int,default=918252)
    parser.add_argument("--repeat",type=Path,action="append",default=[])
    parser.add_argument("--out",type=Path,required=True)
    parser.add_argument("--strict",action="store_true")
    args = parser.parse_args()
    fixtures = list(cases(args.count,args.seed))
    data = "".join(line+"\n" for line,_ in fixtures)
    actual = run(args.native,data)
    for other in args.repeat:
        if actual != run(other,data):
            raise ValueError(f"Inconsistent native output from {other}")
    reference = run(args.reference,data)
    results,stats,boxes,sections = {},Counter(),[],[]
    for index,((line,row),a,b) in enumerate(zip(fixtures,actual.splitlines(),reference.splitlines(),strict=True),1):
        native, rust = parse(a),parse(b)
        independent(row,native,stats)
        if native["overlap"] != native["reverse"]:
            stats["asymmetric_decisions"] += 1
        if row[0] not in (-2,-3):
            if not native["offset"]:
                stats["offset_refusals"] += 1
            elif row[0]>0 and len(native["offset"]) < 1+row[0]*5:
                stats["offset_collapses"] += 1
        if row[0]>0 and native["section"]!=[-1.] and rust["section"]!=[-1.]:
            stats["successful_sections"] += 1
        if row[0]>0 and row[1] in (10,11) and row[3] in (0,1):
            stats["near_flush"] += 1
        for name,values in native.items():
            if name=="offset" and row[0] in (-2,-3):
                continue
            compare(name,values,rust[name],results,index)
            if name in ("offset","section") and (values!=rust[name]) and (
                    not values or not rust[name] or values==[-1.] or rust[name]==[-1.]):
                stats[name+"_status_errors"] += 1
        box = box_case(row,native)
        if box:
            x,y,w,h,frame,section = box
            z,height = line.split()[-11:-9]
            boxes.append(" ".join(map(str,[x,y,z,w,h,height,*frame]))+"\n")
            sections.append((index,section))
    raw = run(args.smlib,"".join(boxes))
    for (index,section),line in zip(sections,raw.splitlines(),strict=True):
        values = smlib_edges(list(map(float,line.split())))
        stats["smlib_curves"] += len(values)
        compare("smlib_edges",*match_edges(section,values),results,index)
    report = dict(seed=args.seed,count=args.count,input_sha256=hashlib.sha256(data.encode()).hexdigest(),
                  native_sha256=hashlib.sha256(actual.encode()).hexdigest(),comparisons=results,
                  independent=stats,identical_replays=len(args.repeat))
    output = json.dumps(report,ensure_ascii=False,sort_keys=True,indent=2)+"\n"
    args.out.write_text(output)
    print(output,end="")
    if any(k.endswith("_errors") or k=="unexpected_refusals" for k in stats):
        raise SystemExit(1)
    if any(s["length_errors"] or s["value_errors"] or
           (args.strict and s["tested"]!=s["bit_equal"]) for s in results.values()):
        raise SystemExit(1)


if __name__ == "__main__":
    main()
