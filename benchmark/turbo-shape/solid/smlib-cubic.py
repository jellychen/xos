"""Check every child control polygon against SMLib, SolidCore and midpoint restrictions."""

import argparse
from collections import Counter, defaultdict
import hashlib
import json
import math
from pathlib import Path
import random
import struct
import subprocess

REFERENCE = 'NVIDIA USD BRep 3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5'
POLYGON = struct.Struct('=12d')
PIECE = struct.Struct('=13d')


def cases(seed, count):
    rng = random.Random(seed)
    fixtures = [
        (0,0,0, .001,.002,0, .002,.001,0, 0,100,0),
        (0,0,0, 1,0,0, 0,.0001,0, 1,.0001,0),
        (0,0,0, 1,0,0, 0,.00001,0, 1,.00001,0),
        (0,0,0, 1,2,0, 3,1,0, 3,1,0),
        (0,0,0, 0,0,0, 3,1,0, 4,2,0),
        (0,0,0, 1,1,0, 0,1,0, 1,0,0),
        (0,0,0, 1,1.e-5,0, 2,0,0, 3,0,0),
        (0,0,0, 1,math.nextafter(1.e-5,1.),0, 2,0,0, 3,0,0),
        (0,)*12,
    ]
    for i in range(count):
        if i < len(fixtures):
            yield 'fixture', list(fixtures[i])
            continue
        scale = 10.**rng.uniform(-2., 3.)
        name = ('general','fold','line','stationary','tiny','slow','closed','distant',
                'cusp','overshoot','boundary','planar')[i % 12]
        row = [scale*rng.uniform(-1.,1.) for _ in range(12)]
        if name == 'fold':
            h = 10.**rng.uniform(-5.,-1.)
            row = [0,0,0, scale,0,0, 0,h,0, scale,h,0]
        elif name == 'line':
            row = [x for j in range(4) for x in [j*scale,0,0]]
        elif name == 'stationary':
            if i//12 % 2:
                row[3:6] = row[:3]
            else:
                row[6:9] = row[9:]
        elif name == 'tiny':
            row = [x*2.e-5/scale for x in row]
        elif name == 'slow':
            row = [0,0,0,.001,.002,0,.002,.001,0,0,scale,0]
        elif name == 'closed':
            row[9:] = row[:3]
        elif name == 'distant':
            row = [1.e6+x for x in row]
        elif name == 'cusp':
            row = [0,0,0, scale,scale,0, 0,scale,0, scale,0,0]
        elif name == 'overshoot':
            row = [0,0,0, -scale,0,0, 2*scale,0,0, scale,0,0]
        elif name == 'boundary':
            row = [0,0,0, scale,1.e-5*(1.+rng.uniform(-1.e-8,1.e-8)),0,
                   2*scale,0,0, 3*scale,0,0]
        elif name == 'planar':
            row[2::3] = [0.]*4
        yield name, row


def records(data, rust=False):
    pos = 0
    while pos < len(data):
        start = pos
        if not rust:
            pos += 16
        size, = struct.unpack_from('=d', data, pos)
        if not 1 <= size <= 100000 or not size.is_integer():
            raise ValueError(size)
        pos += 8 + int(size)*PIECE.size
        if pos > len(data):
            raise ValueError('truncated record')
        yield data[start:pos]


def verify(row, record):
    # Reconstruct the dyadic tree independently. A matching leaf consumes its entire interval.
    spans = list(PIECE.iter_unpack(record[8:]))
    pending = [(row,0)]
    for code,*controls in spans:
        if code not in (0,1,2) or (code == 2 and len(spans) != 1):
            raise ValueError('partial rollback')
        while True:
            parent,depth = pending.pop()
            if controls == parent:
                break
            if depth >= 53:
                raise ValueError('changed span')
            a,b,c,d = [parent[j:j+3] for j in range(0,12,3)]
            mid = lambda u,v: [(x+y)*.5 for x,y in zip(u,v)]
            ab,bc,cd = mid(a,b),mid(b,c),mid(c,d)
            left,right = mid(ab,bc),mid(bc,cd)
            center = mid(left,right)
            pending.extend([(center+right+cd+d,depth+1),(a+ab+left+center,depth+1)])
        if code == 0:
            a,d = controls[:3],controls[9:]
            direction = [y-x for x,y in zip(a,d)]
            den = math.fsum(x*x for x in direction)
            previous = 0.
            for j in (3,6):
                point = controls[j:j+3]
                dot = math.fsum((y-x)*v for x,y,v in zip(a,point,direction))
                t = min(1.,max(0.,dot/den)) if den else 0.
                if math.dist(point,[x+t*v for x,v in zip(a,direction)]) > 1.e-5+1.e-12:
                    raise ValueError('chord deviation')
                if depth and (not previous < dot < den or den <= 1.e-10):
                    raise ValueError('folded or collapsed child')
                previous = dot
    if pending:
        raise ValueError('uncovered interval')
    return len(spans), spans[0][0] == 2


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ('native','smlib','rust','output'):
        parser.add_argument(key,type=Path)
    parser.add_argument('--count',type=int,default=1024)
    parser.add_argument('--seed',type=int,default=29549)
    parser.add_argument('--strict-rust',action='store_true')
    args = parser.parse_args()
    if args.count < 9:
        parser.error('at least nine inputs required')
    report = dict(reference=REFERENCE,seed=args.seed,count=args.count)
    source = b''.join(POLYGON.pack(*row) for _,row in cases(args.seed,args.count))
    report['input_sha256'] = hashlib.sha256(source).hexdigest()
    streams = []
    for key in ('smlib','native','checked','rust'):
        cmd = [args.native,'--checked'] if key == 'checked' else [getattr(args,key)]
        data = subprocess.check_output(cmd,input=source,timeout=600)
        report[key+'_sha256'] = hashlib.sha256(data).hexdigest()
        streams.append(records(data,key=='rust'))
    groups,examples = defaultdict(Counter),defaultdict(list)
    for i,((name,row),oracle,actual,checked,rust) in enumerate(zip(cases(args.seed,args.count),*streams,strict=True)):
        stats = groups[name]
        stats['calls'] += 1
        for key,rec in (('native',actual[16:]),('checked',checked[16:])):
            n,refused = verify(row,rec)
            stats[key+'_pieces'] += n
            stats[key+'_split'] += n > 1
            stats[key+'_refused'] += refused
        for key,diff in (('bound',oracle[:8]!=actual[:8]),('class',oracle[8:16]!=actual[8:16]),
                         ('pieces',oracle[16:]!=actual[16:]),('rust',actual[16:]!=rust),
                         ('checked_rust',checked[16:]!=rust)):
            if diff:
                stats[key+'_different'] += 1
                if len(examples[key]) < 12:
                    examples[key].append(i)
    report.update(groups=groups,examples=examples)
    args.output.write_text(json.dumps(report,indent=2,allow_nan=False)+'\n')
    print(sum(groups.values(),Counter()),dict(examples))
    if report['smlib_sha256'] != report['native_sha256'] or (args.strict_rust and examples):
        raise SystemExit(1)


if __name__ == '__main__':
    main()
