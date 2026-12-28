"""Compare the original SolidCore planner and native SMLib tetrahedral differences."""

import argparse
from collections import Counter
from concurrent.futures import ThreadPoolExecutor
import hashlib
import json
import math
from pathlib import Path
import random
from statistics import median
import struct
import subprocess


def number(bits):
    return struct.unpack("d", struct.pack("Q", bits))[0]


def batch(cmd, rows):
    """One row per immutable source model. Stop immediately on a truncated response."""
    proc = subprocess.run(cmd, input=("\n".join(rows)+"\n").encode(), capture_output=True)
    output = proc.stdout.decode().splitlines()
    if proc.returncode or len(output) != len(rows):
        raise RuntimeError((cmd, proc.returncode, len(output), rows[min(len(output), len(rows)-1)],
                            proc.stderr[-400:]))
    return output


def sample(index, rng, invalid=False):
    """Three independent setbacks on axis-aligned, rotated and skew three-edge corners."""
    kind = index % 6
    name = ("axis", "rotated", "tie", "oblique", "skew", "sloped")[kind]
    lengths = [rng.randint(88, 198)/8 for _ in range(3)]
    a, b, c = lengths
    offset = [rng.randint(-80, 80)/8 for _ in range(3)]
    axes = [(a,0.,0.), (0.,b,0.), (0.,0.,c)]
    if kind in (1, 2):
        angle = math.pi/4 if kind == 2 else rng.uniform(-math.pi, math.pi)
        co, si = math.cos(angle), math.sin(angle)
        axes = [(a*co,a*si,0.), (-b*si,b*co,0.), (0.,0.,c)]
    elif kind == 3:
        axes = [(a,0.,0.), (2.,b,0.), (-1.,0.,c)]
    elif kind == 4:
        axes = [(a,-1.5,.75), (1.,b,.5), (-2.,1.,c)]
    elif kind == 5:
        axes = [(a,1.,-2.), (-.5,b,-1.), (0.,0.,c)]
    stock = [tuple(offset[j] + sum(axes[k][j] for k in range(3) if v & (1<<k))
                   for j in range(3)) for v in range(8)]
    distances = [rng.randint(3,28)/8 for _ in range(3)]
    n = (1,1,1,2,3,4,6,8)[(index//6)%8]
    ids = rng.sample(range(8),n)
    reach = 0.
    if invalid:
        case = (index//48)%12
        if case == 0:
            ids.append(ids[0])
            name="duplicate"
        elif case==1:
            reach=1.
            name="outside"
        elif case==2:
            distances[0]=-1.
            name="negative"
        elif case==3:
            distances[1]=0.
            name="zero"
        elif case==4:
            distances[2]=100.
            name="excess"
        elif case==5:
            distances=[10.]*3
            ids=list(range(8))
            name="overlap"
        elif case==6 and kind==0:
            distances=[a,b,c]
            ids=ids[:1]
            name="ends"
        elif case==7:
            reach=1.e-6
            name="near"
    fields=[x for p in stock for x in p]+distances+[len(ids)]
    for v in ids:
        p=stock[v]
        fields.extend((v,p[0]+reach,p[1],p[2]))
    return name,stock," ".join(map(str,fields))


def tool_line(stock, plan):
    """Pass the same grown tetrahedra to SMLib, orienting each base away from the apex."""
    raw=iter(map(int,plan.split()))
    count=next(raw)
    fields=[x for p in stock for x in p]+[count]
    loss=0.
    for _ in range(count):
        at=stock[next(raw)]
        for _ in range(3):
            next(raw)
        p=[[number(next(raw)) for _ in range(3)] for _ in range(3)]
        normal=[number(next(raw)) for _ in range(3)]
        for _ in range(17):
            next(raw)
        loss+=number(next(raw))
        next(raw)
        mid=[(p[0][i]+p[1][i]+p[2][i])*(1./3.) for i in range(3)]
        base=[[m+(x-m)*2. for x,m in zip(v,mid)] for v in p]
        u,v=([x-y for x,y in zip(arm,p[0])] for arm in p[1:])
        if sum(normal[i]*(u[(i+1)%3]*v[(i+2)%3]-u[(i+2)%3]*v[(i+1)%3]) for i in range(3))>0.:
            base[1],base[2]=base[2],base[1]
        for q in base:
            fields.extend(q)
        fields.extend(x+(x-m)*.5 for x,m in zip(at,mid))
    assert next(raw,None) is None
    return " ".join(map(str,fields)),loss


def models(size, invalid=False):
    rng=random.Random(502917)
    batch_size = 512 if invalid else 128
    for start in range(0,size,batch_size):
        yield [sample(i,rng,invalid) for i in range(start,min(start+batch_size,size))]


def plan_run(size, rust, serial, tbb):
    """Share a single reference stream, but compare each executable independently."""
    programs = {"solidcore": [rust], "serial": [serial, "--plan"], "tbb": [tbb, "--plan"]}
    report = {k: dict(samples=size, groups={}, examples={}) for k in ("serial", "tbb")}
    hashes = {k: hashlib.sha256() for k in ("inputs", *programs)}
    with ThreadPoolExecutor(max_workers=len(programs)) as pool:
        for rows in models(size, True):
            lines = [row[2] for row in rows]
            pending = {k: pool.submit(batch, cmd, lines) for k, cmd in programs.items()}
            outputs = {k: job.result() for k, job in pending.items()}
            for k, data in (("inputs", lines), *outputs.items()):
                hashes[k].update(("\n".join(data) + "\n").encode())
            for name, result in report.items():
                for (kind, _, line), a, b in zip(rows, outputs["solidcore"], outputs[name]):
                    key = "rejected" if a == b == "0" else ("exact" if a == b else "different")
                    result["groups"].setdefault(kind, Counter())[key] += 1
                    if key == "different" and kind not in result["examples"]:
                        result["examples"][kind] = dict(input=line, solidcore=a, local=b)
    for name, result in report.items():
        result["hashes"] = dict(inputs=hashes["inputs"].hexdigest(),
                                solidcore=hashes["solidcore"].hexdigest(),
                                local=hashes[name].hexdigest())
    return report


def expected(stock, plan):
    """Build analytic coordinates and signed volume from three affine box vectors."""
    fields=list(map(int,plan.split()))
    vertices={i:p for i,p in enumerate(stock)}
    for i in range(fields[0]):
        start=1+i*35
        del vertices[fields[start]]
        for j in range(3):
            off=start+4+3*j
            vertices[8+3*i+j]=tuple(number(v) for v in fields[off:off+3])
    a,b,c=([x-y for x,y in zip(stock[k],stock[0])] for k in (1,2,4))
    volume=sum(a[j]*(b[(j+1)%3]*c[(j+2)%3]-b[(j+2)%3]*c[(j+1)%3]) for j in range(3))
    return vertices,volume


def inspect(line, expected_points):
    """Resolve ordered loops to unique corner labels, never reversing directed uses."""
    data=iter(map(int,line.split()))
    ns=next(data)
    volume=number(next(data))
    nv,ne,nf=(next(data) for _ in range(3))
    assert nv-ne+nf==2 and nv==len(expected_points) and math.isfinite(volume)
    loops=[]
    actual={}
    labels={tuple(round(x,7) for x in p):k for k,p in expected_points.items()}
    assert len(labels)==nv
    directed=set()
    for _ in range(nf):
        ring=[]
        for _ in range(next(data)):
            bits=tuple(next(data) for _ in range(3))
            point=tuple(number(x) for x in bits)
            key=tuple(round(x,7) for x in point)
            label=labels.get(key)
            if label is None:
                label=min(expected_points,key=lambda k:math.dist(expected_points[k],point))
            assert math.dist(expected_points[label],point)<1.e-9
            assert actual.setdefault(label,bits)==bits
            ring.append(label)
        assert len(ring)>=3 and len(ring)==len(set(ring))
        for a,b in zip(ring,ring[1:]+ring[:1]):
            assert (a,b) not in directed
            directed.add((a,b))
        start=ring.index(min(ring))
        loops.append(tuple(ring[start:]+ring[:start]))
    assert next(data,None) is None and len(actual)==nv and len(directed)==2*ne
    assert all((b,a) in directed for a,b in directed)
    assert all(sum(1 for a,b in directed if a==v)==3 for v in actual)
    return ns,volume,sorted(loops),actual


def geometry_run(size,rust,original,local,other):
    """Replay equal operands in each build, including multiple independent tetrahedra."""
    groups,examples={},{}
    worst={}
    stats=Counter()
    gaps=Counter()
    programs={"smlib":original,"serial":local,"tbb":other}
    times={k:[] for k in programs}
    hashes={k:hashlib.sha256() for k in ("inputs","tools",*programs)}
    cuts=0
    for cases in models(size):
        lines=[r[2] for r in cases]
        plans=batch([rust],lines)
        tools=[tool_line(row[1],plan) for row,plan in zip(cases,plans)]
        refs=[p[0] for p in tools]
        streams={k:batch([exe],refs if k=="smlib" else lines) for k,exe in programs.items()}
        for k,v in (("inputs",lines),("tools",refs)):
            hashes[k].update(("\n".join(v)+"\n").encode())
        for i,(kind,stock,line) in enumerate(cases):
            cuts+=int(plans[i].split(maxsplit=1)[0])
            vertices,stock_volume=expected(stock,plans[i])
            true_volume=stock_volume-tools[i][1]
            records={}
            for name,stream in streams.items():
                hashes[name].update((stream[i].partition(" ")[2]+"\n").encode())
                if stream[i]=="0":
                    continue
                try:
                    record=inspect(stream[i],vertices)
                except (AssertionError,StopIteration,ValueError):
                    continue
                error=abs(record[1]-true_volume)
                gaps[name+"_analytic_volume"]=max(gaps[name+"_analytic_volume"],error)
                if error<1.e-10*true_volume:
                    records[name]=record
            maxima=[]
            key="invalid_or_refused"
            if len(records)==3:
                ref,ts,tbb=(records[p] for p in programs)
                assert ts[1:]==tbb[1:]
                if ref[2]!=ts[2]:
                    key="directed_topology"
                else:
                    delta=max(abs(number(x)-number(y)) for k in ref[3]
                              for x,y in zip(ref[3][k],ts[3][k]))
                    for metric, gap in (("coordinate", delta), ("volume", abs(ref[1]-ts[1]))):
                        if gap > gaps[metric]:
                            maxima.append(metric)
                            gaps[metric] = gap
                    key="canonical_bits" if ref[3]==ts[3] else "within_tolerance"
                    if abs(ref[1]-ts[1]) >= 1.e-10*abs(ref[1]):
                        key="volume_mismatch"
                    if delta>=1.e-9:
                        key="coordinate_mismatch"
                    if streams["smlib"][i].partition(" ")[2]==streams["serial"][i].partition(" ")[2]:
                        stats["raw_equal"]+=1
                    if ref[1]==ts[1]:
                        stats["volume_bits"]+=1
                    for name,record in records.items():
                        times[name].append(record[0])
            stats[key]+=1
            groups.setdefault(kind,Counter())[key]+=1
            tag=f"{kind}/{key}"
            if tag not in examples or maxima:
                sample_data = dict(input=line, plan=plans[i], tool=refs[i],
                                   raw={k:v[i] for k,v in streams.items()})
                examples.setdefault(tag, sample_data)
                for metric in maxima:
                    worst[metric] = sample_data
    return dict(samples=size,corners=cuts,counts=stats,groups=groups,examples=examples,worst=worst,
                max_abs=gaps,median_ns={k:median(v) for k,v in times.items() if v},
                hashes={k:h.hexdigest() for k,h in hashes.items()})


def main():
    parser=argparse.ArgumentParser()
    for arg in ("solidcore","smlib","serial","tbb","report"):
        parser.add_argument(arg,type=Path)
    parser.add_argument("--plans",default=100000,type=int)
    parser.add_argument("--bodies",default=10080,type=int)
    args=parser.parse_args()
    if min(args.plans,args.bodies)<1:
        parser.error("both counts must be positive")
    report = plan_run(args.plans, args.solidcore, args.serial, args.tbb)
    for name, plan in report.items():
        print(name, plan["groups"], flush=True)
    geo=geometry_run(args.bodies,args.solidcore,args.smlib,args.serial,args.tbb)
    print(geo["counts"],geo["max_abs"],geo["median_ns"],flush=True)
    report["body"]=geo
    args.report.write_text(json.dumps(report,indent=2,sort_keys=True)+"\n")
    if report["serial"]!=report["tbb"] or report["serial"]["examples"]:
        raise SystemExit("planner differs")
    if geo["hashes"]["serial"]!=geo["hashes"]["tbb"] or (
            geo["counts"]["within_tolerance"]+geo["counts"]["canonical_bits"]!=args.bodies):
        raise SystemExit("body replay mismatch")


if __name__=="__main__":
    main()
