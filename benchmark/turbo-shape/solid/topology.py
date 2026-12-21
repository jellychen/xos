"""Replay canonical numbering on sparse, reversed, shared, open and invalid topology records."""

import argparse
from collections import Counter
import hashlib
import json
from pathlib import Path
import random
import statistics
import subprocess

KINDS = ('solid', 'hole', 'reversed', 'seam', 'pole', 'wire', 'nested', 'sheet',
         'junction', 'multiple', 'mixed', 'identifiers', 'empty', 'shared', 'disconnected',
         'repeat', 'duplicate-face', 'duplicate-edge', 'missing-face', 'unused-face',
         'missing-edge', 'unused-edge')
REFERENCE = 'SolidCraft 2e34587e1c246dbce92b509ae07a7022344798c8 kernel-api canonical'


def fixture(i, rng):
    kind = KINDS[i % len(KINDS)]
    used = set()
    def fresh():
        while True:
            x = rng.getrandbits(64)
            if x not in used and x not in (0,2**64-1):
                used.add(x)
                return x

    faces, edges, regions = [], [], []
    def polygon(rings, oriented):
        table = {}
        for loops in rings:
            forward = kind != 'reversed' and bool(rng.randrange(2))
            face = fresh()
            oriented.append((face,forward))
            stored = []
            for cycle in loops:
                ordered = []
                for p,q in zip(cycle,cycle[1:]+cycle[:1]):
                    key = min(p,q),max(p,q)
                    if key not in table:
                        edge = fresh()
                        a,b = (p,q) if rng.randrange(2) else (q,p)
                        edges.append((edge,a,b))
                        table[key] = (edge,a)
                    edge,first = table[key]
                    ordered.append((edge,p==first))
                if not forward:
                    ordered = [(e,not direction) for e,direction in reversed(ordered)]
                stored.append(ordered)
            faces.append((face,stored))

    def prism():
        cap = [[],[]]
        walls = []
        for hole in range(1+(rng.randrange(1,4) if kind=='hole' else 0)):
            n = rng.randint(3,9)
            a,b = [[fresh() for _ in range(n)] for _ in range(2)]
            if kind=='identifiers':
                a[0],b[0] = 0,2**64-1
            cap[0].append(a[::-1])
            cap[1].append(b)
            for j in range(n):
                k = (j+1)%n
                walls.append([[a[j],a[k],b[k],b[j]]])
        oriented = []
        polygon(cap+walls, oriented)
        rng.shuffle(oriented)
        return (0,oriented,[])

    def wire():
        v = [fresh() for _ in range(rng.randint(2,8))]
        result = []
        for a,b in zip(v,v[1:]):
            e = fresh()
            edges.append((e,a,b))
            result.append(e)
        return result

    if kind == 'empty':
        regions = [(False,[(0,[],[]),(1,[]),(2,fresh())])] if rng.randrange(2) else []
    elif kind == 'wire':
        regions = [(False,[(1,wire()),(2,fresh())])]
    elif kind in ('seam','pole','repeat','mixed'):
        v,a,b,f = [fresh() for _ in range(4)]
        edges.extend([(a,v,v),(b,v,v)])
        uses = [(a,True),(b,True),(a,False)]
        if kind == 'repeat':
            uses *= rng.randint(2,9)
        loops = [uses]
        if kind in ('pole','mixed'):
            loops.extend([fresh(),v])
        faces.append((f,loops))
        shells = [(0,[(f,False)],wire() if kind=='mixed' else [])]
        if kind=='mixed':
            shells.extend([(2,fresh()),(1,wire())])
        regions = [(False,shells)]
    elif kind in ('sheet','junction'):
        a,b = fresh(),fresh()
        oriented = []
        polygon([[[a,b,fresh()]] for _ in range(1 if kind=='sheet' else 4)],oriented)
        regions = [(False,[(0,oriented,[])])]
    else:
        shell = prism()
        regions = [(False,[shell]),(False,[shell])]
        if kind in ('nested','multiple','disconnected'):
            extra = prism()
            if kind=='nested':
                inner = prism()
                regions = [(False,[shell]),(False,[shell,extra]),(True,[extra,inner]),(False,[inner])]
            else:
                regions[0][1].append(extra)
                regions.append((False,[extra]))
                if kind=='multiple':
                    regions[0][1].extend([(1,wire()),(2,fresh())])
        if kind=='shared':
            regions[1] = (False,[(0,[(f,not d) for f,d in reversed(shell[1])],[])])
        if kind=='duplicate-face':
            faces.append(faces[0])
        if kind=='duplicate-edge':
            edges.append(edges[0])
        if kind=='missing-face':
            faces.pop()
        if kind=='unused-face':
            faces.append((fresh(),[]))
        if kind=='missing-edge':
            edges.pop()
        if kind=='unused-edge':
            edges.append((fresh(),fresh(),fresh()))

    rng.shuffle(faces)
    rng.shuffle(edges)
    return encode(regions, faces, edges)


def encode(regions, faces, edges):
    words = [len(regions)]
    def directed(items):
        words.append(len(items))
        for x,d in items:
            words.extend([x,int(d)])
    for void,shells in regions:
        words.extend([int(void),len(shells)])
        for tag,*shell in shells:
            words.append(tag)
            if tag==0:
                directed(shell[0])
            if tag<2:
                words.extend([len(shell[-1]),*shell[-1]])
            else:
                words.append(shell[0])
    words.append(len(faces))
    for f,loops in faces:
        words.extend([f,len(loops)])
        for ring in loops:
            if isinstance(ring,int):
                words.extend([1,ring])
            else:
                words.append(0)
                directed(ring)
    words.append(len(edges))
    for item in edges:
        words.extend(item)
    return (' '.join(map(str,words))+'\n').encode()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for arg in ('native','reference','report'):
        parser.add_argument(arg,type=Path)
    parser.add_argument('--seed',type=int,default=71977)
    parser.add_argument('--count',type=int,default=2200)
    parser.add_argument('--timing',type=Path)
    args = parser.parse_args()
    if args.count < len(KINDS):
        parser.error('need at least one of each input family')
    rng = random.Random(args.seed)
    groups, statuses = Counter(),Counter()
    hashes = {name: hashlib.sha256() for name in ('input','reference','native')}
    commands = {'native':args.native,'reference':args.reference}
    for first in range(0,args.count,1024):
        batch = range(first,min(args.count,first+1024))
        source = b''.join(fixture(i,rng) for i in batch)
        hashes['input'].update(source)
        output = {}
        for key,command in commands.items():
            result = subprocess.run([command],input=source,capture_output=True,check=True,timeout=90)
            hashes[key].update(result.stdout)
            output[key] = result.stdout.splitlines()
        connectivity = subprocess.run([args.native,'--connectivity'],input=source,
                                      capture_output=True,check=True,timeout=90).stdout.splitlines()
        for i,original,current,graph in zip(batch,output['reference'],output['native'],
                                            connectivity,strict=True):
            if original != current:
                raise ValueError((i,KINDS[i%len(KINDS)],original[:250],current[:250]))
            status = int(current.split(b' ',1)[0])
            if status != max(0,i%len(KINDS)-15):
                raise ValueError(('unexpected result',i,status))
            if not status:
                kind = KINDS[i%len(KINDS)]
                words = iter(map(int,graph.split()))
                sheet,faces = next(words),next(words)
                if sheet != int(kind in ('seam','pole','sheet')):
                    raise ValueError(('unexpected sheet predicate',i,kind))
                adjacency = [[next(words) for _ in range(next(words))] for _ in range(faces)]
                if list(words) or any(f in row or row != sorted(set(row)) or
                                      any(f not in adjacency[g] for g in row)
                                      for f,row in enumerate(adjacency)):
                    raise ValueError(('asymmetric incidence',i,kind))
                if kind=='junction' and (faces!=4 or any(len(row)!=3 for row in adjacency)):
                    raise ValueError(('lost nonmanifold face',i))
            elif graph != original:
                raise ValueError(('inconsistent refusal',i))
            statuses[status] += 1
            groups[KINDS[i%len(KINDS)]] += 1
        if first == 0 and args.timing:
            times = {'native':[],'reference':[]}
            for k in range(7):
                order = list(commands)
                if k%2:
                    order.reverse()
                for key in order:
                    result = subprocess.run([commands[key]],input=source,capture_output=True,check=True,timeout=90)
                    if result.stdout.splitlines()!=output['reference']:
                        raise ValueError('timing replay mismatch')
                    times[key].append(int(result.stderr)*1.e-6)
            samples = {k: dict(ms=v,median_ms=statistics.median(v)) for k,v in times.items()}
            print(samples)
            args.timing.write_text(json.dumps(dict(count=len(batch),seed=args.seed,
                input_sha256=hashes['input'].hexdigest(),times=samples),indent=2)+'\n')
    report = dict(reference=REFERENCE,count=args.count,seed=args.seed,groups=groups,statuses=statuses)
    report.update({key+'_sha256':h.hexdigest() for key,h in hashes.items()})
    if report['reference_sha256']!=report['native_sha256']:
        raise ValueError('transcript mismatch')
    args.report.write_text(json.dumps(report,indent=2)+'\n')
    print(statuses,report['native_sha256'])


if __name__=='__main__':
    main()
