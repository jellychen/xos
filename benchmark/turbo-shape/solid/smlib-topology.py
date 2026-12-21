"""Check actual SMLib primitive incidence, sheet predicates and every neighbour set."""

import argparse
from collections import Counter
import hashlib
import json
from pathlib import Path
import random
import subprocess

REFERENCE = 'NVIDIA USD BRep 3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5'
FAMILIES = ('rectangle', 'disk', 'box', 'cylinder', 'frustum', 'partial-cone',
            'sphere', 'partial-sphere', 'torus', 'partial-torus', 'sector')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('native','smlib','rust','report'):
        parser.add_argument(name,type=Path)
    parser.add_argument('--seed',type=int,default=91441)
    parser.add_argument('--rounds',type=int,default=64)
    args = parser.parse_args()
    if args.rounds <= 0:
        parser.error('need at least one sample for each family')
    rng = random.Random(args.seed)
    params = ''.join(f'{i} {10.**rng.uniform(-1.,3.):.17g}\n'
                     for _ in range(args.rounds) for i in range(len(FAMILIES))).encode()
    expected = subprocess.check_output([args.smlib],input=params,timeout=180)
    records = [line.split(b'|') for line in expected.splitlines()]
    if len(records) != len(FAMILIES)*args.rounds:
        raise ValueError('incomplete SMLib output')
    source = b''.join(row+b'\n' for row,_ in records)
    oracle = b''.join(row+b'\n' for _,row in records)
    def run(*command):
        return subprocess.run(command,input=source,capture_output=True,check=True,timeout=180).stdout
    answers = run(args.native,'--connectivity')
    rust = run(args.rust)
    native = run(args.native)
    groups = {name: Counter() for name in FAMILIES}
    for i,(a,b,r,t) in enumerate(zip(oracle.splitlines(),answers.splitlines(),
                                      rust.splitlines(),native.splitlines(),strict=True)):
        name = FAMILIES[i%len(FAMILIES)]
        if r != t or not r.startswith(b'0 '):
            raise ValueError(('numbering',i,name,r[:180],t[:180]))
        if a != b:
            raise ValueError(('connectivity',i,name,a,b))
        words = iter(map(int,a.split()))
        sheet,faces = next(words),next(words)
        if sheet != int(name in ('rectangle','disk')):
            raise ValueError(('sheet',i,name,sheet))
        graph = [[next(words) for _ in range(next(words))] for _ in range(faces)]
        if list(words) or any(f in row or row!=sorted(set(row)) or
                               any(f not in graph[g] for g in row) for f,row in enumerate(graph)):
            raise ValueError(('asymmetric adjacency',i))
        groups[name].update(bodies=1,faces=faces,sheets=sheet,neighbours=sum(map(len,graph)))
    report = dict(reference=REFERENCE,seed=args.seed,rounds=args.rounds,groups=groups)
    for name,data in dict(params=params,source=source,oracle=oracle,answers=answers,
                          rust=rust,native=native).items():
        report[name+'_sha256'] = hashlib.sha256(data).hexdigest()
    args.report.write_text(json.dumps(report,indent=2)+'\n')
    print(sum(groups.values(),Counter()))


if __name__=='__main__':
    main()
