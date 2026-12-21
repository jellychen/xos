"""Audit SMLib plane fits and SolidCore polyline and band operators on shared inputs."""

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

KINDS = ('empty', 'single', 'flat', 'line', 'axis', 'ramp', 'repeated', 'corners', 'loop',
         'noise', 'scatter', 'arc', 'tiny', 'offset', 'ties', 'vertical', 'helix', 'sliver')
REFERENCE = 'NVIDIA USD BRep 3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5'
FIT = struct.Struct('<9d')
STROKE = struct.Struct('<4d')


def generate(rng, index):
    kind = KINDS[index % len(KINDS)]
    n = {'empty': 0, 'single': 1, 'corners': 8, 'ties': 5}.get(kind, rng.randint(4, 43))
    scale = rng.choice((.5, 2., 100., 12., .025))
    origin = rng.uniform(-100., 100.)
    tol = rng.choice((0., 1.e-7, 1.e-4, .01, .25, 1., 10.))
    step = rng.choice((0., 1.e-5, .03, 1., 3., 30.))
    points = []
    for k in range(n):
        u = k/n
        x, y, z = (rng.uniform(-scale, scale) for _ in range(3))
        if kind == 'flat':
            z = origin
        elif kind == 'line':
            x, y, z = k, 2*k, -3*k
        elif kind == 'axis':
            x, y = 3., 4.
        elif kind == 'ramp':
            z = x*3. + y*.25 + origin
        elif kind == 'repeated':
            x, y, z = (points[-1] if k%3 else (x, y, z))
        elif kind == 'corners':
            x, y, z = (float((k >> p) & 1)*scale for p in range(3))
        elif kind in ('loop', 'arc', 'helix'):
            t = 2.*math.pi*u
            x, y = scale*math.cos(t), scale*math.sin(t)
            z = origin*u if kind == 'helix' else origin
        elif kind == 'noise':
            z *= .75*tol
        elif kind == 'tiny':
            x, y, z = x*1.e-12, y*1.e-12, z*1.e-12
        elif kind == 'offset':
            x, y, z = x+1.e8, y-1.e8, z+1.e8
        elif kind == 'ties':
            x, y, z = [(0.,0.,0.), (1.,0.,0.), (0.,1.,0.), (-1.,0.,0.), (0.,0.,0.)][k]
        elif kind == 'vertical':
            y = origin
        elif kind == 'sliver':
            x, y, z = u, u+1.e-8*y, 0.
        points.append((x,y,z))
    if kind == 'loop':
        points[-1] = points[0]
    trace = [rng.uniform(-3.,3.) for _ in range(4)]
    axis = [rng.uniform(-3.,3.) for _ in range(4)]
    radii = [rng.uniform(0.,2.) for _ in range(2)]
    which = index % 11
    if which == 1:
        trace[2:] = trace[:2]
    elif which == 2:
        axis[2:] = axis[:2]
    elif which == 3:
        radii = [0.,0.]
    elif which == 4:
        radii[0] = -1.
    elif which == 5:
        trace, axis, radii = [-2.,1.,2.,1.], [-1.,0.,1.,0.], [1.,1.]
    elif which == 6:
        trace, axis, radii = [-2.,1.,2.,1.], [1.,0.,-1.,0.], [1.,1.]
    args = [tol, step]+trace+axis+radii
    data = struct.pack(f'<I{12+3*n}d', n, *args, *(x for p in points for x in p))
    return kind, points, args, data


def execute(exe, data):
    result = subprocess.run([exe], input=data, capture_output=True, check=True)
    return result.stdout, int(result.stderr or 0)


def unpack(data, count):
    offset = 0
    for _ in range(count):
        fit = data[offset:offset+FIT.size]
        offset += FIT.size
        hit = data[offset:offset+24]
        length = int(STROKE.unpack_from(data, offset)[3])
        offset += STROKE.size
        path = data[offset:offset+24*length]
        offset += len(path)
        yield fit, hit, path
    if offset != len(data):
        raise ValueError('unexpected result length')


def valid_path(points, path, tolerance):
    kept = list(struct.iter_unpack('<3d', path))
    if len(points) <= 2:
        return kept == points
    if not kept or kept[0] != points[0] or kept[-1] != points[-1]:
        return False
    # Repeated positions make a surviving index ambiguous. Check all candidate chords.
    index = 0
    for start, end in zip(kept, kept[1:]):
        delta = [x-y for x, y in zip(end, start)]
        denom = sum(x*x for x in delta)
        for i in range(index+1, len(points)):
            if points[i] == end:
                index = i
                break
            value = sum((x-y)*z for x,y,z in zip(points[i],start,delta))/denom if denom else 0.
            t = min(1., max(0., value))
            nearest = [x+t*y for x,y in zip(start,delta)]
            if math.dist(nearest,points[i]) > tolerance+1.e-10:
                return False
        else:
            return False
    return all(point == points[-1] for point in points[index:])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('native','smlib','rust','output'):
        parser.add_argument(name, type=Path)
    parser.add_argument('--count', type=int, default=4096)
    parser.add_argument('--seed', type=int, default=72874)
    parser.add_argument('--timing', type=Path)
    args = parser.parse_args()
    if args.count < len(KINDS):
        parser.error('include every group')
    rng = random.Random(args.seed)
    counts, types = Counter(), Counter()
    by_kind = {kind: Counter() for kind in KINDS}
    samples = {}
    hashes = {name: hashlib.sha256() for name in ('input','native_fit','smlib_fit','native_stroke','rust_stroke')}
    for offset in range(0, args.count, 2048):
        batch = [generate(rng,i) for i in range(offset,min(args.count,offset+2048))]
        data = b''.join(row[-1] for row in batch)
        hashes['input'].update(data)
        native, ref, rust = (execute(exe, data)[0] for exe in (args.native, args.smlib, args.rust))
        hashes['smlib_fit'].update(ref)
        if len(ref) != FIT.size*len(batch):
            raise ValueError('truncated fit output')
        for i, (row, x, y) in enumerate(zip(batch, unpack(native,len(batch)), unpack(rust,len(batch)), strict=True)):
            kind, points, params, _ = row
            fit, hit, path = x
            other = ref[FIT.size*i:FIT.size*(i+1)]
            hashes['native_fit'].update(fit)
            hashes['native_stroke'].update(hit+struct.pack('<I',len(path))+path)
            hashes['rust_stroke'].update(y[1]+struct.pack('<I',len(y[2]))+y[2])
            p, q, r = map(FIT.unpack, (fit, other, y[0]))
            stats = by_kind[kind]
            stats['count'] += 1
            types[int(p[0])] += 1
            if fit != other:
                stats['smlib_diff'] += 1
                samples.setdefault('smlib', [offset+i,kind,p,q])
            if fit != y[0]:
                stats['rust_fit_diff'] += 1
                samples.setdefault('rust', [offset+i,kind,p,r])
            if (p[0]>=4) != (r[0]>=4) or (p[0]>=4 and fit[8:56] != y[0][8:56]):
                stats['rust_plane_diff'] += 1
            if kind in ('axis','line') and p[0]>=4:
                stats['collinear_plane'] += 1
            if points and p[0] == 4:
                max_abs = max(abs(sum((v-c)*n for v,c,n in zip(point,p[1:4],p[4:7]))) for point in points)
                if max_abs > params[0]+1.e-10:
                    stats['outside_unsigned_tolerance'] += 1
            if hit != y[1]:
                stats['band_diff'] += 1
                samples.setdefault('band', [offset+i,params,hit.hex(),y[1].hex()])
            if path != y[2]:
                stats['path_diff'] += 1
                samples.setdefault('path', [offset+i,kind,len(path),len(y[2])])
            if not valid_path(points,path,params[0]):
                stats['path_invalid'] += 1
                samples.setdefault('path_invalid',[offset+i,kind,params[:2]])
            counts['input_points'] += len(points)
            counts['output_points'] += len(path)//24
            counts['contacts'] += int(struct.unpack_from('<d',hit)[0])
    counts.update(sum(by_kind.values(),Counter()))
    report = dict(reference=REFERENCE, seed=args.seed, totals=counts, types=types, by_kind=by_kind,
                  examples=samples, sha256={k:v.hexdigest() for k,v in hashes.items()})
    args.output.write_text(json.dumps(report, indent=2, allow_nan=False)+'\n')
    print(counts, types)
    if args.timing:
        timings = {'native': [], 'smlib': []}
        for _ in range(11):
            timings['native'].append(execute(args.native,data)[1])
            timings['smlib'].append(execute(args.smlib,data)[1])
        ns = {name:statistics.median(values) for name,values in timings.items()}
        timing = dict(seed=args.seed,first=offset,count=len(batch),rounds_ns=timings,
                      median_ns=ns, ratio=ns['smlib']/ns['native'])
        args.timing.write_text(json.dumps(timing,indent=2)+'\n')
    if any(counts[key] for key in ('smlib_diff','path_diff','band_diff','path_invalid')):
        raise SystemExit('point operation drift')


if __name__ == '__main__':
    main()
