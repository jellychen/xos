"""Evaluate equal-order plane bridges, retaining native tensor and endpoint diagnostics."""
import argparse
import csv
import math
import struct
import subprocess
from collections import Counter
from pathlib import Path


def cases():
    """Increasing rails on the native +Z top faces, four bridge directions."""
    for order in (1, 2, 3):
        for axis in (0, 1):
            for sign in (1, -1):
                for n in (5, 11, 17, 21, 53, 101):
                    # Transverse gap, longitudinal translation, height change, two rail lengths.
                    rails = [(10., 0., 0., 8., 8.), (10., 0., 1., 8., 8.),
                             (10., 4., 1., 8., 8.), (10., -3., -1., 8., 8.),
                             (7., 0., 3., 6., 10.), (15., -3., -4., 12., 5.),
                             (3.25, 1.75, .25, 5.125, 4.),
                             (24.125, -6.5, 7.75, 19., 26.75)]
                    for group, (gap, shift, rise, a, b) in enumerate(rails):
                        p = [10., 0., 3.] if group < 4 else [-4.375, 2.125, -8.5]
                        q = [p[0]+sign*gap, p[1]+shift, p[2]+rise]
                        if axis:
                            p[0], p[1] = p[1], p[0]
                            q[0], q[1] = q[1], q[0]
                        yield [order, n, axis, *p, a, *q, b]


def skew_cases():
    """Rotate the second rail about global Z, then tilt its support around the rail."""
    for yaw in (-18., 0., 22.):
        for tilt in (-14., 0., 17.):
            if yaw == tilt == 0.:
                continue
            a, b = math.radians(yaw), math.radians(tilt)
            u = [math.cos(a)*math.cos(b), math.sin(a)*math.cos(b), -math.sin(b)]
            v = [-math.sin(a), math.cos(a), 0.]
            for order in (1, 2, 3):
                for n in (5, 11, 17, 21, 53, 101):
                    for shift, z, length in ((1.5, 4., 7.), (-2., 1., 10.)):
                        yield [order, n, 0, 10., 0., 3., 8., 24., shift, z, length, *u, *v]


def skew_boundary(row, metadata, samples):
    """Check the original tangent direction independently in 3D on each plane."""
    p, q, u, v = row[3:6], row[7:10], row[11:14], row[14:17]
    last = row[1]-1
    normal = [-u[2]*v[1], u[2]*v[0], u[0]*v[1]-u[1]*v[0]]
    if math.dist(values(metadata), (1., normal[2], 1., 1.)) > 1.e-12:
        raise ValueError("skew support or side disagreement")

    def point(side, t):
        if side:
            return [x+row[10]*t*y for x,y in zip(q,v)]
        return [p[0], p[1]+row[6]*t, p[2]]

    def tangent(side, i):
        d = [x-y for x,y in zip(point(1,i/last), point(0,i/last))]
        n = normal if side else (0., 0., 1.)
        s = sum(x*y for x,y in zip(d,n))
        projected = [x-s*y for x,y in zip(d,n)]
        factor = math.hypot(*d)/math.hypot(*projected)
        return [x*factor for x in projected]

    for k in range(9):
        lo, rest = divmod(k*last, 8)
        for side, offset in enumerate((0, 33)):
            left, right = tangent(side,lo), tangent(side,min(lo+1,last))
            want = [x+(y-x)*rest/8. for x,y in zip(left,right)]
            j = 45*k+offset
            if math.dist(samples[j:j+3], point(side,k/8.)) > 1.e-8:
                raise ValueError("skew rail endpoint")
            if math.dist(samples[j+3:j+6], want) > 1.e-7:
                raise ValueError("skew transverse tangent")


def run(exe, data, *flags):
    return subprocess.run([str(exe.resolve()), *flags], input=data, text=True, check=True,
                          stdout=subprocess.PIPE).stdout.splitlines()


def values(row):
    result = tuple(map(float, row))
    if not all(map(math.isfinite, result)):
        raise ValueError("nonfinite")
    return result


def check_boundary(row, metadata, samples):
    """Confirm support orientation and the native full-chord transverse tangent at both ends."""
    _, count, axis, *coords = row
    p, a, q, b = coords[:3], coords[3], coords[4:7], coords[7]
    right = (q[axis] > p[axis]) == (axis == 0)
    if values(metadata) != (1., 1., float(right), float(right)):
        raise ValueError("unexpected support normals or direction flags")
    def station(j):
        delta = [x-y for x, y in zip(q,p)]
        delta[1-axis] += (b-a)*j/(count-1)
        scale = math.dist(delta, [0.]*3)/math.hypot(*delta[:2])
        return (scale*delta[0], scale*delta[1], 0.)

    for k in range(9):
        left, end = p[:], q[:]
        left[1-axis] += a*k/8.
        end[1-axis] += b*k/8.
        # Linear skinning interpolates neighboring station derivatives, not the speed.
        lo, rest = divmod(k*(count-1), 8)
        high = min(lo+1, count-1)
        tangent = [x+(y-x)*rest/8. for x,y in zip(station(lo), station(high))]
        for j, point in ((45*k, left), (45*k+33, end)):
            if math.dist(samples[j:j+3], point) > 1.e-8:
                raise ValueError("mismatched rail endpoints")
            if math.dist(samples[j+3:j+6], tangent) > 1.e-7:
                raise ValueError("unexpected native contact direction")


def decode(exe, data, reference, *flags):
    selected = skew_cases if "--skew" in flags else cases
    nets = iter(run(exe, data, "--net", *flags))
    for idx, (src, row) in enumerate(zip(selected(), run(exe, data, *flags), strict=True)):
        tag, *metadata = next(nets).split()
        head = row.split()
        if int(tag) != idx or head[0] != tag:
            raise ValueError("stream order")
        if reference:
            if head[1:5] != metadata:
                raise ValueError("direction disagreement")
            head = [tag, *head[5:]]
        if head[1] != "ok":
            yield None
            continue
        shape = tuple(map(int, head[2:6]))
        if shape[2] != src[1] or shape[3] != 2*src[0]+2 or head[6] != "0":
            raise ValueError("unexpected tensor layout")
        u, v = [values(next(nets).split()[1:]) for _ in range(2)]
        if len(u) != shape[0]+shape[2]+1 or len(v) != shape[1]+shape[3]+1:
            raise ValueError("incomplete knots")
        net = []
        for i in range(shape[2]):
            label, station, *p = next(nets).split()
            if label != "P" or int(station) != i or len(p) != 3*shape[3]:
                raise ValueError("incomplete net")
            net.extend(values(p))
        samples = values(head[7:])
        if len(samples) != 405:
            raise ValueError("incomplete samples")
        if reference:
            (skew_boundary if "--skew" in flags else check_boundary)(src, metadata, samples)
        yield shape, u, v, net, samples, metadata
    if next(nets, None) is not None:
        raise ValueError("trailing net")


def worst(a, b, starts):
    return max(math.dist(a[i:i+3], b[i:i+3]) for i in starts)


def bits(a, b):
    return len(a) == len(b) and all(struct.pack(">d", x) == struct.pack(">d", y)
                                    for x, y in zip(a, b))


def compare(ref, test, order):
    if ref is None or test is None:
        return dict(result="both-refused" if ref is test else "refused")
    dims, u, v, p, samples, _ = ref
    other, a, b, q, out, _ = test
    knots = bits(u, a) and bits(v, b)
    gap = worst(p, q, range(0, len(p), 3))
    xyz = worst(samples, out, (k+i for k in range(0,405,45) for i in (0,*range(12,36,3))))
    deriv = [worst(samples, out, (k+i+3*d for k in range(0,405,45) for i in (0,33)))
             for d in (1, 2, 3)]
    exact = bits(p, q) and bits(samples, out) and knots and dims == other
    ok = dims == other and knots and max(gap, xyz) <= 1.e-8 and max(deriv[:order]) <= 1.e-7
    return dict(result="exact" if exact else "within" if ok else "different",
                degrees=f"{other[0]}/{other[1]}", knots_exact=knots, net_exact=bits(p, q),
                pole_error=gap, point_error=xyz, d1=deriv[0], d2=deriv[1], d3=deriv[2])


def support_inputs(native, local, data, report):
    """Read geometry before either blend. The original run on two native boxes stays separate."""
    rows = data.splitlines()
    native_inputs = run(native, data, "--skew", "--support")
    local_inputs = run(local, data, "--skew", "--support")
    replay = []
    for i, (src, row, a, b) in enumerate(zip(rows, report, native_inputs, local_inputs, strict=True)):
        sid, *p = a.split()
        tid, *q = b.split()
        if int(sid) != i or int(tid) != i or len(p) != 12 or len(q) != 12:
            raise ValueError("incomplete support geometry")
        x, y = values(p), values(q)
        row["rail_input_error"] = worst(x, y, (0, 3))
        row["plane_input_error"] = worst(x, y, (6, 9))
        if max(row["rail_input_error"], row["plane_input_error"]) > 1.e-10:
            raise ValueError("mismatched physical support")
        row["native_support"] = " ".join(p)
        row["local_support"] = " ".join(q)
        replay.append(src+" "+row["local_support"]+"\n")
    return "".join(replay)


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("local", type=Path)
    p.add_argument("--smlib", type=Path, required=True)
    mode = p.add_mutually_exclusive_group()
    mode.add_argument("--before", type=Path)
    mode.add_argument("--stations", action="store_true", help="run local cubic stations as the baseline")
    p.add_argument("--csv", type=Path)
    p.add_argument("--strict", action="store_true")
    p.add_argument("--skew", action="store_true", help="288 nonparallel or tilted stock pairs")
    p.add_argument("--exact", action="store_true",
                   help="require bit equality on identical inputs and strict independent checks")
    args = p.parse_args()
    selected = skew_cases if args.skew else cases
    extra = ["--skew"] if args.skew else []
    data = "".join(" ".join(map(str, (i,*row)))+"\n" for i,row in enumerate(selected()))
    ref = list(decode(args.smlib, data, True, *extra))
    report = [dict(case_id=i, input=" ".join(map(str,row)), directions=" ".join(item[-1]),
                   native_degree=f"{item[0][0]}/{item[0][1]}")
              for i,(row,item) in enumerate(zip(selected(), ref, strict=True))]
    replay = None
    if args.skew:
        common = support_inputs(args.smlib, args.local, data, report)
        replay = list(decode(args.smlib, common, True, "--skew", "--replay"))
    for name, path in (("before", args.local if args.stations else args.before), ("local",args.local)):
        if path is None:
            continue
        flags = ["--stations"] if name == "before" and args.stations else []
        for i, (row, result) in enumerate(zip(selected(), decode(path, data, False, *extra, *flags), strict=True)):
            for key,value in compare(ref[i],result,row[0]).items():
                report[i][name+"_"+key] = value
            if name == "local" and replay is not None:
                for key, value in compare(replay[i], result, row[0]).items():
                    report[i]["replay_"+key] = value
        print(name, Counter(r[name+"_result"] for r in report))
        for key in ("pole_error","point_error","d1","d2","d3"):
            print(key, max(r.get(name+"_"+key,0.) for r in report))
    if replay is not None:
        print("same-input native solve", Counter(r["replay_result"] for r in report))
    if args.csv:
        with args.csv.open("w", newline="") as fp:
            writer = csv.DictWriter(fp,list(dict.fromkeys(k for r in report for k in r)),lineterminator="\n")
            writer.writeheader()
            writer.writerows(report)
    if (args.strict or args.exact) and any(row["local_result"] not in ("exact","within") for row in report):
        raise SystemExit(1)
    exact_key = "replay_result" if replay is not None else "local_result"
    if args.exact and any(row[exact_key] != "exact" for row in report):
        raise SystemExit(1)


if __name__ == "__main__":
    main()
