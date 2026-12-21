"""Compare the parameter, recomputed geometric objective and solver record separately."""

import argparse
from collections import Counter, defaultdict
from decimal import Decimal, localcontext
import hashlib
import json
import math
from pathlib import Path
import random
import struct
import subprocess
import tempfile

REFERENCE = 'NVIDIA USD BRep 3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5'
RECORD = struct.Struct('=4d')


def cases(seed, count):
    rng = random.Random(seed)
    for i in range(count):
        kind = (i//16) % 8
        poly = kind < 5
        degree = 3 if poly else 1+i % 16
        size = 4 if poly else degree+1+rng.randrange(1, 10)
        name = ('cubic', 'fold', 'line', 'coincident', 'tiny', 'rational', 'multiple', 'distant')[kind]
        internal = sorted(rng.uniform(.03, .97) for _ in range(size-degree-1))
        if kind == 6:
            internal[:min(degree, len(internal))] = [internal[0]]*min(degree, len(internal))
        knots = [0.]*(degree+1)+internal+[1.]*(degree+1)
        scale = 10.**rng.uniform(-9., -3.) if kind == 4 else 10.**rng.uniform(-1., 3.)
        origin = 1.e6 if kind == 7 else 0.
        points = [[origin+scale*rng.uniform(-1., 1.) for _ in range(3)] for _ in range(size)]
        if kind == 1:
            eps = 10.**rng.uniform(-10., -.25)
            points = [(0., 0., 0.), (scale, 0., 0.), (0., eps, 0.), (scale, eps, 0.)]
        if kind == 2:
            points = [(j*scale, 0., 0.) for j in range(4)]
        if kind == 3:
            points[1 if i % 2 else 2] = points[0 if i % 2 else 3]
        weights = [1. if poly else rng.uniform(.2, 4.) for _ in points]
        poles = [v for pt, w in zip(points, weights) for v in [*(x*w for x in pt), w]]
        a, b = (0., 1.) if i % 3 else (rng.uniform(0., .4), rng.uniform(.6, 1.))
        t = [a, b, (a+b)/2., rng.uniform(a,b), rng.uniform(a,b)][i % 5]
        if kind == 6 and i % 4 == 0:
            a, b, t = 0., 1., internal[0]
        row = knots+poles+[a, b, t]
        yield name, a, b, points, struct.pack(f'=3I{len(row)}d', degree, size, poly, *row)


def cubic_value(points, t, radius):
    # Independently differentiate the control polygon, then evaluate both difference polygons.
    def diff(a, b):
        return [y-x for x, y in zip(a, b)]
    edges = [diff(a,b) for a,b in zip(points,points[1:])]
    v = [3.*math.fsum(((1.-t)**2*x, 2.*t*(1.-t)*y, t*t*z)) for x,y,z in zip(*edges)]
    s = math.hypot(*v)
    if not radius:
        return s*s
    acc = [6.*((1.-t)*(y-x)+t*(z-y)) for x,y,z in zip(*edges)]
    cross = [v[j]*acc[k]-v[k]*acc[j] for j,k in ((1,2),(2,0),(0,1))]
    area = math.hypot(*cross)
    return s**3/area if s > 1.e-12 and area > 1.e-12 else math.inf


def decimal_radius(points, parameter):
    """Revisit nearly singular evaluations without a model-space zero cutoff."""
    with localcontext() as ctx:
        ctx.prec = 80
        t = Decimal(parameter)
        edges = [[Decimal(y)-Decimal(x) for x,y in zip(p,q)] for p,q in zip(points,points[1:])]
        v = [3*((1-t)**2*x+2*t*(1-t)*y+t*t*z) for x,y,z in zip(*edges)]
        a = [6*((1-t)*(y-x)+t*(z-y)) for x,y,z in zip(*edges)]
        speed = sum(x*x for x in v).sqrt()
        area = sum((v[j]*a[k]-v[k]*a[j])**2 for j,k in ((1,2),(2,0),(0,1))).sqrt()
        return dict(speed=float(speed), cross_length=float(area),
                    radius=float(speed**3/area) if area else None)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('native', 'reference', 'report'):
        parser.add_argument(name, type=Path)
    parser.add_argument('--seed', type=int, default=45817)
    parser.add_argument('--count', type=int, default=4096)
    parser.add_argument('--strict-shape', action='store_true')
    args = parser.parse_args()
    if args.count < 1:
        parser.error('expected positive input count')
    report = dict(reference=REFERENCE, count=args.count, seed=args.seed)
    with tempfile.TemporaryDirectory() as directory:
        source = Path(directory)/'curves'
        with source.open('wb') as output:
            for *_, row in cases(args.seed, args.count):
                output.write(row)
        report['input_sha256'] = hashlib.sha256(source.read_bytes()).hexdigest()
        records = []
        for key in ('reference','native'):
            path = Path(directory)/key
            elapsed = subprocess.check_output([getattr(args,key), source, path], timeout=240)
            print(key, float(elapsed)/1.e6, 'ms')
            data = path.read_bytes()
            if len(data) != 2*args.count*RECORD.size:
                raise ValueError('incorrect output size')
            report[key+'_sha256'] = hashlib.sha256(data).hexdigest()
            records.append(RECORD.iter_unpack(data))
        groups = defaultdict(Counter)
        examples = {}
        misses = []
        for i,(name,a,b,points,_) in enumerate(cases(args.seed,args.count)):
            for radius in (False, True):
                key = name+('_radius' if radius else '_speed')
                stats = groups[key]
                stats['calls'] += 1
                oracle, actual = [next(it) for it in records]
                if RECORD.pack(*oracle) != RECORD.pack(*actual):
                    stats['different'] += 1
                    examples.setdefault(key, [i, oracle, actual])
                ok,t,value,stored = actual
                if not ok:
                    stats['failed'] += 1
                    continue
                if not (a <= t <= b and all(map(math.isfinite,actual)) and value >= 0.):
                    raise ValueError((key, i, actual))
                stats['stale'] += stored != value
                if i//16 % 8 < 5:
                    independent = cubic_value(points,t,radius)
                    miss = abs(independent-value) > 1.e-9*max(1.,value)
                    stats['evaluation_miss'] += miss
                    if miss and len(misses) < 16:
                        misses.append(dict(group=key, index=i, parameter=t, value=value,
                                           independent=independent if math.isfinite(independent) else None,
                                            decimal=decimal_radius(points,t) if radius else None))
                    best = min(cubic_value(points,a+(b-a)*j/16.,radius) for j in range(17))
                    stats['lower_probe'] += best+1.e-9*max(1.,value) < value
        report.update(groups=groups, examples=examples, evaluation_examples=misses)
        args.report.write_text(json.dumps(report,indent=2,allow_nan=False)+'\n')
        print(sum(groups.values(),Counter()))
        if examples or (args.strict_shape and misses) or report['reference_sha256'] != report['native_sha256']:
            raise SystemExit(1)


if __name__ == '__main__':
    main()
