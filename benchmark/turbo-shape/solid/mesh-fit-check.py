"""Compare indexed mesh repair and body reconstruction using the same serialized input."""

import argparse
import collections
import concurrent.futures
import csv
import hashlib
import math
from pathlib import Path
import random
import subprocess
import sys
import time


def prism(profile, height):
    """Triangulate a convex section with bottom, top and side walls."""
    n = len(profile)
    p = [(x, y, z) for z in (0., height) for x, y in profile]
    t = []
    for i in range(1, n - 1):
        t.extend([(0, i + 1, i), (n, n + i, n + i + 1)])
    for i in range(n):
        j = (i + 1) % n
        t.extend([(i, j, j + n), (i, j + n, i + n)])
    return p, t


def tube(n, height):
    """Generate two annuli joined by inside and outside walls."""
    p = [(radius * math.cos(i*math.tau/n), radius*math.sin(i*math.tau/n), z)
         for z in (0.,height) for radius in (4.,2.) for i in range(n)]
    t = []
    for i in range(n):
        j=(i+1)%n
        for a,b,c,d in [(i,j,j+2*n,i+2*n),(i+n,i+3*n,j+3*n,j+n),
                        (i,i+n,j+n,j),(i+2*n,j+2*n,j+3*n,i+3*n)]:
            t.extend([(a,b,c),(a,c,d)])
    return p,t


def pair(a, b):
    """Preserve both components, including their distinct triangle indices."""
    p, t = a
    q, f = b
    return p + q, t + [tuple(k + len(p) for k in face) for face in f]


def examples(seed):
    """Mix closed solids, input defects, strict tolerance boundaries and nested shells."""
    rng = random.Random(4118 + seed)
    a, b, c = (rng.randrange(40, 120) / 4 for _ in range(3))
    square = [(0., 0.), (a, 0.), (a, b), (0., b)]
    p, t = prism(square, c)
    base = (p, t)
    yield "box", base
    yield "reversed", (p, [(i, k, j) if rng.randrange(2) else (i, j, k) for i, j, k in t])
    yield "triangle-hole", (p, t[1:])
    yield "quad-hole", (p, [f for i, f in enumerate(t) if i not in (1, 3)])
    yield "two-holes", (p, t[4:])
    yield "doubled", (p, t + [t[0], t[3]])
    yield "fin", (p + [(0., -b, -a)], t + [(0, 1, 8), (1, 0, 8)])
    yield "crowded", (p + [(0., -b, -a)], t + [(0, 1, 8)])
    yield "slit", (p + [(a / 2, 0., 0.)], t[:4] + [(0, 8, 5), (8, 1, 5)] + t[5:])
    yield "sliver", (p + [(a / 2, 0., 0.)], t[:4] + [(0, 8, 5), (8, 1, 5)] + t[5:] + [(0, 1, 8)])
    yield "near", (p + [(a + 0.0003, 0., 0.)], [(0, 2, 8)] + t[1:])
    yield "collapsed", (p, t + [(0, 0, 3)])
    yield "loose", (p + [(a*2, b, c), (a*2+.1, b, c), (a*2, b+.1, c)], t + [(8,9,10)])
    yield "flat", (p[:4], [(0,1,2), (0,2,3)])
    yield "isolated", (p, [t[2]])
    yield "bad-index", (p, t + [(0,1,100)])
    yield "empty", ([], [])
    yield "tiny-wall", prism(square, 0.0002)
    yield "tetra", ([(0.,0.,0.),(a,0.,0.),(0.,b,0.),(0.,0.,c)], [(0,2,1),(0,1,3),(0,3,2),(1,2,3)])
    yield "tri-prism", prism(square[:3], c)
    yield "frustum", (p[:4] + [(x*.5, y*.5, z) for x,y,z in p[4:]], t)
    for count in [8, 16, 32]:
        section = [(math.cos(i * math.tau / count)*4, math.sin(i * math.tau / count)*4) for i in range(count)]
        q,f = prism(section, c)
        yield f"round-{count}", (q,f)
        yield f"rim-{count}", (q,f[2*(count-2):])
    def scale(k):
        return ([(a*.5 + k*(x-a*.5), b*.5 + k*(y-b*.5), c*.5 + k*(z-c*.5)) for x,y,z in p],t)
    yield "separated", pair(base, ([(x+2*a,y,z) for x,y,z in p],t))
    yield "intersection", pair(base, ([(x+a*.3,y+b*.3,z+c*.3) for x,y,z in p],t))
    yield "nested-positive", pair(base,scale(.6))
    yield "nested-three-positive", pair(pair(base,scale(.6)),scale(.2))
    yield "pinched", pair(base, ([(x+a,y+b,z+c) for x,y,z in p],t))
    yield "shared-edge", pair(base, ([(x+a,y+b,z) for x,y,z in p],t))
    def reverse(mesh):
        points, faces = mesh
        return points, [(a,c,b) for a,b,c in faces]
    yield "inward-cavity", pair(base, reverse(scale(.6)))
    yield "oriented-island", pair(pair(base, reverse(scale(.6))),scale(.2))
    yield "through-bore", tube(32,c)
    yield "split-soup", ([p[k] for face in t for k in face],
                         [(i,i+1,i+2) for i in range(0,3*len(t),3)])
    yield "jitter", ([(x+rng.uniform(-1e-8,1e-8),y,z) for x,y,z in p],t)
    yield "overlap-duplicate", pair(base,base)
    yield "collinear", ([(0.,0.,0.),(a,0.,0.),(2*a,0.,0.)],[(0,1,2)])
    yield "inconsistent-strip", (p, [(0,1,2), (0,2,3), (0,2,4)])
    yield "short-tetra", ([(0.,0.,0.),(a,0.,0.),(0.,b,0.),(.0004,.0004,.0004)],
                          [(0,2,1),(0,1,3),(0,3,2),(1,2,3)])
    yield "translated", ([(x+1e5,y-2e4,z+3e5) for x,y,z in p], t)
    angle = .08*(1+seed)
    u,v = math.cos(angle),math.sin(angle)
    yield "tilted", ([(u*x+v*z,y,u*z-v*x) for x,y,z in p],t)
    count = 12 + seed % 16
    w = rng.uniform(0.,.1)
    section = [(math.cos(i*math.tau/count)*a,math.sin(i*math.tau/count)*b) for i in range(count)]
    q,f = prism(section,c)
    yield "ellipse", (q, f)
    yield "missing-facets", (q, [row for row in f if rng.random()>w])
    yield "deformed", ([(x,y,z+w*math.sin(x) if z else z) for x,y,z in q], f)



def cases(rounds):
    """Select both operations independently, keeping invalid and declined cases."""
    for seed in range(rounds):
        for name, (p, t) in examples(seed):
            for op in ('R', 'C'):
                tolerance = (0.05, 0.001, 0.25, 1.0)[seed % 4]
                yield name, op, tolerance, p, t
        for tol in [0., 1.000001, 0.0000001]:
            yield "tolerance", "C", tol, p, t


def encode(rows):
    """Use round-tripping decimal strings, including signed zero."""
    return ''.join(' '.join(map(str, (i, op, tol, len(p), len(t), *(v for a in p+t for v in a)))) + '\n'
                   for i, (_,op,tol,p,t) in enumerate(rows))


def reference(driver, data, jobs=1):
    """Run isolated SolidCore sessions while preserving and checking the global row order."""
    lines = data.splitlines(keepends=True)
    if jobs < 1 or not lines:
        raise ValueError("expected positive worker count and nonempty requests")
    workers = min(jobs, len(lines))
    size = len(lines) if workers == 1 else math.ceil(len(lines) / (4 * workers))
    program = driver.resolve()

    def run(start):
        batch = lines[start:start + size]
        result = subprocess.check_output([program], input=b"".join(batch), timeout=600)
        ids = [line.partition(b" ")[0] for line in result.splitlines()]
        if not result.endswith(b"\n") or ids != [line.partition(b" ")[0] for line in batch]:
            raise ValueError(f"reference reply out of sequence at batch {start}")
        return result

    begin = time.monotonic()
    if workers == 1:
        output = run(0)
    else:
        with concurrent.futures.ThreadPoolExecutor(workers) as pool:
            output = b"".join(pool.map(run, range(0, len(lines), size)))
    print(f"reference rows={len(lines)} jobs={workers} elapsed_s={time.monotonic()-begin:.6f}")
    return output


def tokens(line, index):
    """Validate stream alignment and finite coordinates before making comparisons."""
    fields = line.split()
    if int(fields[0]) != index:
        raise ValueError(f"wrong row {index}")
    state = fields[1]
    if state in ('refused', 'invalid-record'):
        if len(fields) != 2:
            raise ValueError("data after refusal")
        return state, []
    if state == 'repair':
        data = list(map(float, fields[2:]))
        if len(data) != 17 + 3*int(data[16]+data[1]):
            raise ValueError(f"repair buffers {index}")
    else:
        if state not in ('Faceted', 'Analytic') or len(fields) != 8 + 3*int(fields[3]):
            raise ValueError(f"body layout {index}")
        data = [int(fields[2] == 'true'), *map(float, fields[3:])]
    if not all(map(math.isfinite, data)):
        raise ValueError(f"nonfinite {index}")
    return state, data


def inspect_repair(data):
    """Independently check incidence, index range and the complete reported counts."""
    nt, nv = int(data[1]), int(data[16])
    tri = list(map(int, data[17+3*nv:]))
    sides = collections.Counter()
    incident = collections.defaultdict(dict)
    for i in range(0, 3*nt, 3):
        a,b,c = tri[i:i+3]
        if min(a,b,c) < 0 or max(a,b,c) >= nv or len({a,b,c}) != 3:
            raise ValueError("invalid output triangle")
        for u,v,w in ((a,b,c),(b,c,a),(c,a,b)):
            if v in incident[u]:
                raise ValueError("duplicate directed side")
            incident[u][v] = w
            sides[min(u,v),max(u,v)] += 1
    boundary = sum(n == 1 for n in sides.values())
    if boundary != data[12] or data[13] or max(sides.values()) != 2 and not boundary:
        raise ValueError("repair report inconsistent")
    for link in incident.values():
        first = set(link).difference(link.values())
        if len(first) > 1:
            raise ValueError("multiple open fans")
        v = next(iter(first or link))
        while v in link:
            v = link.pop(v)
        if link:
            raise ValueError("disconnected vertex fan")


def body_comparison(x, y):
    """Match each vertex at most once and keep topology separate from mass."""
    area, volume = [abs(a-b)/max(1.,abs(a)) for a,b in zip(x[4:6],y[4:6])]
    if x[:4] != y[:4]:
        return 'topology', '', area, volume
    pending = [y[i:i+3] for i in range(6,len(y),3)]
    worst = 0.
    for i in range(6,len(x),3):
        d,j = min((math.dist(x[i:i+3],q),j) for j,q in enumerate(pending))
        worst = max(worst,d)
        pending.pop(j)
    if worst > 1e-7 or max(area,volume) > 1e-8:
        return 'geometry',worst,area,volume
    return 'within',worst,area,volume


def compare(rows, original, local):
    """Preserve all refusals, invalid records, ordering and representation differences."""
    for i, (case, a, b) in enumerate(zip(rows,original.splitlines(),local.splitlines(),strict=True)):
        name, op, tol, p, t = case
        source,x = tokens(a,i)
        target,y = tokens(b,i)
        report = dict(id=i,scenario=name,operation=op,tolerance=tol,source=source,local=target)
        if op == 'R' and y:
            inspect_repair(y)
        if op == 'C' and y:
            if not y[0] or y[4] <= 0 or y[5] <= 0:
                raise ValueError(f"invalid output body {i}")
            if name in ('inward-cavity','oriented-island','nested-positive','nested-three-positive'):
                scale = 1.-.6**3 + (.2**3 if name in ('oriented-island','nested-three-positive') else 0.)
                expected = p[1][0]*p[2][1]*p[4][2]*scale
                if not math.isclose(expected,y[5],rel_tol=1e-10):
                    raise ValueError(f"incorrect nested volume {i}")
        if not x or not y:
            result = 'both-refused' if target==source else 'local-refused' if not y else 'reference-refused'
        elif op == 'R':
            result = 'exact' if x==y else 'report' if x[:17]!=y[:17] else 'buffers'
        else:
            result,dist,area,volume = body_comparison(x,y)
            if source != target and result=='within':
                result='kind'
            report.update(source_counts='/'.join(str(int(v)) for v in x[1:4]),
                          local_counts='/'.join(str(int(v)) for v in y[1:4]),
                          vertex_max=dist,area_relative=area,volume_relative=volume,
                          source_volume=x[5],local_volume=y[5])
        report['result'] = result
        yield report


def main():
    """Build or reuse a checked source capture and compare each new invocation."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('local', type=Path)
    source = parser.add_mutually_exclusive_group(required=True)
    source.add_argument('--native',type=Path)
    source.add_argument('--reuse',type=Path)
    parser.add_argument('--jobs', type=int, default=1, help='parallel reference drivers')
    parser.add_argument('--rounds',type=int,default=32)
    parser.add_argument('--csv',type=Path)
    parser.add_argument('--strict',action='store_true')
    args = parser.parse_args()
    if args.rounds<1:
        parser.error("rounds must be positive")
    rows=list(cases(args.rounds))
    data=encode(rows).encode()
    subprocess.run([args.local.resolve()],check=True)
    local=subprocess.check_output([args.local.resolve(),'--compare'],input=data,timeout=240)
    if args.native:
        original = reference(args.native, data, args.jobs)
    else:
        if args.reuse.with_suffix('.in').read_bytes()!=data:
            raise ValueError("incompatible reference input")
        original=args.reuse.with_suffix('.ref').read_bytes()
    print('input, reference, local', *(hashlib.sha256(x).hexdigest() for x in (data,original,local)))
    measurements=list(compare(rows,original.decode(),local.decode()))
    if args.csv:
        with args.csv.open('w',newline='') as out:
            fields=list(dict.fromkeys(key for item in measurements for key in item))
            writer=csv.DictWriter(out,fields,lineterminator='\n')
            writer.writeheader()
            writer.writerows(measurements)
    for op in ('R','C'):
        print(op, dict(collections.Counter(item['result'] for item in measurements if item['operation']==op)))
    if args.strict and any(item['result'] not in ('exact','within','both-refused') for item in measurements):
        sys.exit(1)


if __name__=='__main__':
    main()
