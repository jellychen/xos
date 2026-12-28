"""Compare all outline operations on deterministic planar drawings."""
import argparse
from collections import Counter
import hashlib
import json
import math
from pathlib import Path
import random
import subprocess
import statistics
import time


def cases():
    rng = random.Random(782819)
    yield 0., (0, 0), []
    for size in (2, 3, 512, 513):
        yield 1e-7, (0, 0), [(1, 0, 0, 8, 0), (1, 0, 2, 8, 2), (1, 1, 0, 1, 2)][:size] + [
            (0, i, -i) for i in range(3, size)]
    w = math.sqrt(.5)
    # Adjacent floating point values straddle angular and linear boundaries.
    for i in range(2048):
        t = rng.uniform(-math.pi, math.pi)
        x, y = math.cos(t), math.sin(t)
        step = math.inf if i%2 else -math.inf
        p = (x, math.nextafter(y,step))
        start = (1.,0.) if i%3 else (-1.,0.)
        gap = abs(y-p[1])
        arc = (3,0.,0.,*start,x,y)
        near = (3,0.,0.,*start,*p)
        yield gap if i%4 < 2 else 0., p, [
            arc, near, (3,0.,0.,x,y,*start), (1,x,y,0,0), (1,*p,1,1)]
    for i in range(10000):
        scale = rng.choice([1e-6, .2, 1., 32., 1e6])
        x, y = (scale * rng.uniform(-5, 5) for _ in range(2))
        r = scale * rng.uniform(.01, 1.)
        tol = rng.choice([0., 1e-7, scale * 1e-8, scale * 1e-4, scale * 1e-10])
        eps = tol * rng.choice([.1, .6, 1., 1.2])
        a, b, c, d = (x+r,y), (x,y+r), (x-r,y), (x,y-r)
        corners = [(x+r,y+r), (x-r,y+r), (x-r,y-r), (x+r,y-r)]
        ring = [a,b,c,d,a]
        query = rng.choice([a, b, (x,y), (x+eps,y+r), (x+r*w,y+r*w), (x+r*.5,y)])
        line = (1,*a,*b)
        arc = (3,x,y,*a,*b)
        conic = (4,*a,*corners[0],*b,w/(1+w))
        ellipse = (5,x,y,*a,r*.7)
        circle = (2,x,y,r)
        point = (0,*a)
        family = i % 10
        if family == 0:
            pieces = [(4,*ring[j],*corners[j],*ring[j+1],w/(1+w)) for j in range(4)]
            if rng.randrange(2):
                pieces.reverse()
            pieces.insert(2,point)
        elif family == 1:
            pieces = [(3,x,y,*ring[j],*ring[j+1]) for j in range(4)]
            pieces += [arc, arc, (3,x,y,*b,*a), (3,x,y,*a,x+r,y+eps)]
        elif family == 2:
            pieces = [line,(1,*b,*a),(1,x,y,x+r,y),(1,x-r,y,x+eps,y),
                      (1,x+2*r,y,x+4*r,y), (1,x,y,x,y), point, point]
        elif family == 3:
            pieces = [(1,x-r,y,x+r,y),(1,x-r,y+r,x+r,y+r),(1,x,y+eps,x,y+r),
                      (1,x+r,y,*corners[0]), (1,x,y,x+eps,y+eps),arc]
        elif family == 4:
            apex = (x+r*rng.uniform(-4,4),y+eps)
            pieces = [(4,*a,*apex,*c,.6), (4,*c,*apex,*a,.6), conic, conic,
                      (4,*a,x+r*.5,y+r*.5,*b,.4), line]
        elif family == 5:
            knots = [0,0,0,.5,.5,1,1,1]
            weights = [1,w,1,w,1]
            choice = rng.randrange(7)
            if choice == 1:
                knots[4] = .6
            if choice == 2:
                weights[-1] = -1
            if choice == 3:
                weights[3] = 1e8
            if choice == 4:
                knots.pop()
            net = (6,int(choice!=5),2,int(choice==6),5,*a,*corners[0],*b,*corners[1],*c,
                   1,len(knots),*knots,len(weights),*weights)
            pieces = [line, net, net, point]
        elif family == 6:
            net = (6,0,3,0,3,*a,*b,*c,0)
            pieces = [net,(6,0,3,0,3,*c,*b,*a,0),(6,1,2,0,0,0),
                      (6,1,2,0,1,*a,0), (6,1,2,1,3,*a,*b,*c,0),line]
        elif family == 7:
            pieces = [circle,(2,x+eps,y,r),ellipse,(5,x,y,*c,r*.7),circle,point,ellipse]
        elif family == 8:
            pieces = [line,(1,x+r+eps,y,*c),(1,x+r+2*eps,y,*d),
                      (3,x,y,x+r+eps,y,*b),conic,ellipse]
        else:
            pieces = [rng.choice([line,arc,conic,ellipse,circle,point]) for _ in range(5)]
            pieces.extend((1,*(rng.uniform(-1,1)*scale for _ in range(4))) for j in range(3))
            if i%100 == 9:
                tol = -1.
        yield tol, query, pieces


def run(binary, data):
    return subprocess.run([binary], input=data, stdout=subprocess.PIPE, check=True).stdout.splitlines()


def measure(args, data):
    """Alternate launch order. Compare the timed output from both cores every round."""
    samples = {k: [] for k in ('rust_ms', 'native_ms', 'rust_process_ms', 'native_process_ms')}
    programs = [('rust', args.rust), ('native', args.native)]
    expected = None
    for _ in range(5):
        for name, program in programs:
            start = time.perf_counter_ns()
            result = subprocess.run([program, '--timing'], input=data,
                                    capture_output=True, check=True)
            elapsed = time.perf_counter_ns() - start
            if expected is None:
                expected = result.stdout
            if result.stdout != expected:
                raise ValueError(f'Different output during timing of {program}')
            samples[f'{name}_ms'].append(int(result.stderr) / 1e6)
            samples[f'{name}_process_ms'].append(elapsed / 1e6)
        programs.reverse()
    report = {k: round(statistics.median(v), 3) for k, v in samples.items()}
    report.update(drawings=data.count(b'\n'), runs=5)
    if report['drawings'] != 12053:
        raise ValueError('Missing timed inputs')
    print(report)
    args.timings.write_text(json.dumps(report, indent=2) + '\n')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('rust','native','out'):
        parser.add_argument('--'+name, required=True, type=Path)
    parser.add_argument('--replay', type=Path, action='append', default=[])
    parser.add_argument('--timings', type=Path)
    args = parser.parse_args()
    counts = Counter()
    builds = [args.native, *args.replay]
    digest = hashlib.sha256()
    batch = []
    payload = bytearray()

    def compare():
        data = b''.join(batch)
        if args.timings:
            payload.extend(data)
        reference = run(args.rust, data)
        if len(reference) != len(batch):
            raise ValueError('incomplete reference')
        for binary in builds:
            for req, left, right in zip(batch, reference, run(binary, data), strict=True):
                if left != right:
                    a, b = left.split(), right.split()
                    j = next((k for k, v in enumerate(zip(a,b)) if v[0]!=v[1]), min(len(a),len(b)))
                    raise ValueError((binary, req[:520], j, a[j:j+4], b[j:j+4]))
        for req, row in zip(batch, reference, strict=True):
            counts['fields'] += len(row.split())
            digest.update(req+row+b'\n')
        batch.clear()

    for tol, point, pieces in cases():
        counts['drawings'] += 1
        counts['pieces'] += len(pieces)
        tokens = [tol,*point,len(pieces)]
        for piece in pieces:
            tokens.extend(piece)
        batch.append((' '.join(map(str,tokens))+'\n').encode())
        if len(batch)==256:
            compare()
    if batch:
        compare()
    result = dict(counts, builds=len(builds), reference_sha256=digest.hexdigest())
    print(result)
    args.out.write_text(json.dumps(result, indent=2)+'\n')
    if args.timings:
        measure(args, bytes(payload))


if __name__ == '__main__':
    main()
