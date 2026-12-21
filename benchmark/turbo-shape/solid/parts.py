"""Check part histories, retained cycles and shell ownership against cad-values."""

import argparse
from collections import Counter
import hashlib
import json
from pathlib import Path
import random
import statistics
import subprocess

from topology import encode

KINDS = ('single', 'reverse', 'cavity', 'island', 'omit-parent', 'omit-island', 'chain',
         'siblings', 'recursive', 'open', 'pole', 'wire', 'mixed', 'shared-edge',
         'radial', 'empty-list', 'duplicate', 'empty-group', 'range', 'bad-parent',
         'bad-chain', 'bad-open', 'bad-wire', 'bad-face', 'bad-outer')
INVALID = set(KINDS[16:])


def fixture(kind, rng):
    faces, edges, vertices = [], [], []
    regions = [(False, [])]

    def vertex():
        vertices.append(len(vertices))
        return vertices[-1]

    def edge(a, b):
        e = len(edges)
        edges.append((e, a, b))
        return e

    def tetra(shared=None):
        a, b, c, d = [vertex() for _ in range(4)]
        table = {}
        if shared is not None:
            _, a, b = edges[shared]
            table[min(a,b), max(a,b)] = shared
            vertices.pop()
            vertices.pop()
            c, d = vertices[-2:]
        triangles = [(a,c,b), (a,b,d), (a,d,c), (b,c,d)]
        rng.shuffle(triangles)
        shell = (0, [], [])
        for tri in triangles:
            ring = []
            shift = rng.randrange(3)
            tri = tri[shift:] + tri[:shift]
            for x, y in zip(tri, tri[1:] + tri[:1]):
                key = min(x, y), max(x, y)
                if key not in table:
                    table[key] = edge(x,y) if rng.randrange(2) else edge(y,x)
                e = table[key]
                ring.append((e, edges[e][1] == x))
            forward = kind != 'reverse' and bool(rng.randrange(2))
            if not forward:
                ring = [(e, not sense) for e, sense in reversed(ring)]
            shell[1].append((len(faces), forward))
            faces.append((len(faces), [ring]))
        return shell

    def attach(parent, void=False, shared=None):
        shell = tetra(shared)
        regions[parent][1].append(shell)
        regions.append((void, [shell]))
        return len(regions)-1

    first = attach(0)
    groups = [[0]]
    if kind in ('cavity','island','omit-parent','omit-island','chain','siblings','recursive'):
        cavity = attach(first, True)
        if kind != 'cavity':
            island = attach(cavity)
            groups = [[1,0],[0,1]]
            if kind == 'omit-parent':
                groups = [[1]]
            if kind == 'omit-island':
                groups = [[0]]
            if kind in ('chain','siblings','recursive'):
                for _ in range(rng.randrange(1, 5)):
                    if kind != 'siblings':
                        cavity = attach(island, True)
                    island = attach(cavity)
                n = sum(not void for void,_ in regions[1:])
                groups = [rng.sample(range(n), n), list(range(0,n,2)), list(range(1,n,2))]
                if kind == 'recursive':
                    attach(0)
                    groups.append([n,1,0])
    elif kind in ('shared-edge', 'radial'):
        for _ in range(3):
            attach(0, shared=0)
        groups = [[2,0,3,1], [1,3,0], [1], [0,2]]
    elif kind == 'empty-list':
        groups = []
    elif kind == 'empty-group':
        groups = [[0], []]
    elif kind == 'duplicate':
        groups = [[0], [0,0]]
    elif kind == 'range':
        groups = [[0], [1]]
    elif kind == 'bad-parent':
        attach(first)
    elif kind == 'bad-chain':
        ring = faces[0][1][0]
        ring[0] = (ring[0][0], not ring[0][1])
    elif kind == 'bad-open':
        regions[first][1].append(tetra())
    elif kind == 'bad-wire':
        regions[first][1].append((1,[0]))
    elif kind == 'bad-face':
        regions[first][1][0][1].append((0,False))
    elif kind == 'bad-outer':
        regions[first][1].insert(0,(2, vertex()))
    if kind in ('open','mixed'):
        a, b, c = vertex(), vertex(), vertex()
        regions[first][1].append((0,[(len(faces), True)],[]))
        faces.append((len(faces), [[(edge(a,b),True), (edge(b,c),True), (edge(c,a),True)]]))
    if kind in ('pole','mixed'):
        faces[0][1].append(vertex())
        regions[first][1].append((2, vertex()))
    if kind in ('wire','mixed'):
        regions[first][1].append((1,[edge(vertex(),vertex())]))
        regions[first][1][0][2].append(edge(vertex(), vertex()))
    words = [len(vertices), len(groups)]
    for group in groups:
        words.extend((len(group), *group))
    row = encode(regions, faces, edges).rstrip() + b' ' + ' '.join(map(str,words)).encode()
    return row + b'\n', -1 if kind in INVALID else len(groups)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('native','reference','report'):
        parser.add_argument(name, type=Path)
    parser.add_argument('--count', type=int, default=2000)
    parser.add_argument('--seed', type=int, default=52913)
    parser.add_argument('--timing', type=Path)
    args = parser.parse_args()
    if args.count < len(KINDS):
        parser.error('need all fixture types')
    rng = random.Random(args.seed)
    groups, totals = Counter(), Counter()
    programs = {'native': args.native, 'reference': args.reference}
    hashes = {k: hashlib.sha256() for k in ('source', *programs)}

    def run(key):
        result = subprocess.run([programs[key], '--parts'], input=source,
                                capture_output=True, check=True, timeout=120)
        return result.stdout, int(result.stderr)

    for first in range(0, args.count, 500):
        kinds = [KINDS[i%len(KINDS)] for i in range(first, min(first+500, args.count))]
        groups.update(kinds)
        records, expected = zip(*(fixture(k, rng) for k in kinds))
        source = b''.join(records)
        hashes['source'].update(source)
        outputs = {}
        for key in programs:
            outputs[key], _ = run(key)
            hashes[key].update(outputs[key])
        for i, (a,b,count) in enumerate(zip(outputs['reference'].splitlines(),
                                             outputs['native'].splitlines(),expected,strict=True)):
            if a != b or int(a.split(maxsplit=1)[0]) != count:
                raise ValueError((first+i,kinds[i],count,a[:300],b[:300],records[i][:300]))
            if count < 0:
                totals.update(rejected=1)
            else:
                totals.update(accepted=1, parts=count)
        if first == 0 and args.timing:
            times = {key: [] for key in programs}
            for r in range(10):
                for key in list(programs)[::1 if r%2 == 0 else -1]:
                    output, elapsed = run(key)
                    if output != outputs[key]:
                        raise ValueError('unstable output')
                    times[key].append(elapsed)
            medians = {key: statistics.median(v) for key,v in times.items()}
            timing = dict(batch=len(kinds),rounds_ns=times,median_ns=medians,
                          speedup=medians['reference']/medians['native'])
            args.timing.write_text(json.dumps(timing,indent=2)+'\n')
    report = dict(reference='SolidCraft 2e34587e cad-values Brep::part', count=args.count,
                  seed=args.seed, families=groups, totals=totals,
                  sha256={k: h.hexdigest() for k,h in hashes.items()}, mismatches=0)
    args.report.write_text(json.dumps(report,indent=2)+'\n')
    print(args.count, totals)


if __name__ == '__main__':
    main()
