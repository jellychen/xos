"""Verify separation of exterior shells and retained nested geometry against SMLib."""

import argparse
from collections import Counter
import hashlib
import json
from pathlib import Path
import random
import subprocess

from importlib import import_module

REFERENCE = import_module('smlib-topology').REFERENCE


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('native','smlib','report'):
        parser.add_argument(name, type=Path)
    parser.add_argument('--rounds', type=int, default=8)
    parser.add_argument('--seed', type=int, default=65317)
    args = parser.parse_args()
    if args.rounds <= 0:
        parser.error('at least one round required')
    rng = random.Random(args.seed)
    cases = [(roots,depth,10.**rng.uniform(-1.,1.)) for _ in range(args.rounds)
             for roots in range(5) for depth in range(1,7)]
    params = ''.join(f'{n} {d} {s:.17g}\n' for n,d,s in cases).encode()
    records = subprocess.check_output([args.smlib,'--separate'], input=params, timeout=300)
    source, expected = zip(*(row.split(b'|') for row in records.splitlines()))
    data = b'\n'.join(source) + b'\n'
    actual = subprocess.run([args.native,'--separate'], input=data, capture_output=True,
                            check=True,timeout=180).stdout
    totals = Counter()
    for case, a, b in zip(cases,expected,actual.splitlines(),strict=True):
        roots, depth, _ = case
        if a != b:
            raise ValueError((case,a,b))
        words = iter(map(int,b.split()))
        if next(words) != roots:
            raise ValueError(('body count',case))
        ids, sizes = [], []
        for _ in range(roots):
            regions, shells, edges, vertices, faces = [next(words) for _ in range(5)]
            if (regions,edges,vertices,faces) != (shells+1,12*shells,8*shells,6*shells):
                raise ValueError(('box incidence',case))
            local = [next(words) for _ in range(faces)]
            ids.extend(local)
            sides = Counter()
            for r in range(regions):
                void, count = next(words), next(words)
                if (r == 0 and void) or count == 0:
                    raise ValueError(('invalid region', case))
                totals.update(voids=void)
                for _ in range(count):
                    members = tuple(next(words) for _ in range(next(words)))
                    if len(members) != 6 or not set(members).issubset(local):
                        raise ValueError(('invalid shell faces', case))
                    sides[members] += 1
            if len(sides) != shells or set(sides.values()) != {2}:
                raise ValueError(('lost shell side',case))
            sizes.append(shells)
            totals.update(bodies=1, regions=regions, shells=shells, faces=faces,
                          edges=edges, vertices=vertices)
        if sorted(sizes) != sorted(depth-i%depth for i in range(roots)):
            raise ValueError(('lost nesting',case))
        if list(words) or sorted(ids) != list(range(len(ids))):
            raise ValueError(('duplicate or missing face',case))
    report = dict(reference=REFERENCE, seed=args.seed, rounds=args.rounds, cases=len(cases),
                  totals=totals, mismatches=0)
    for name, values in dict(params=params, source=data, reference=b'\n'.join(expected)+b'\n',
                             native=actual).items():
        report[name+'_sha256'] = hashlib.sha256(values).hexdigest()
    args.report.write_text(json.dumps(report,indent=2)+'\n')
    print(len(cases), totals)


if __name__=='__main__':
    main()
