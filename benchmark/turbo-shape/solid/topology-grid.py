"""Stress one closed toroidal incidence graph and verify every wrap-around neighbour."""

import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess
import statistics
import sys
import tempfile


def fixture(size, path, graph):
    # The walk follows +U, +V, -U, -V. Alternate the stored face direction.
    n = size*size
    def handle(i):
        return (0x9e3779b97f4a7c15*(i+1)) % (1<<64)
    def step(f):
        return (f//size)*size+(f+1)%size, (f+size)%n
    with path.open('w') as out, graph.open('w') as neighbours:
        out.write('2 ')
        for _ in range(2):
            out.write(f'0 1 0 {n} ')
            for f in range(n):
                out.write(f'{handle(f)} {int(f%2==0)} ')
            out.write('0 ')
        out.write(f'{n} ')
        neighbours.write(f'0 {n} ')
        for f in range(n):
            right,up = step(f)
            left = (f//size)*size+(f-1)%size
            down = (f-size)%n
            neighbours.write('4 '+' '.join(map(str,sorted((right,up,left,down))))+' ')
        neighbours.write('\n')
        for f in reversed(range(n)):
            right,up = step(f)
            cycle = [(2*f,1),(2*right+1,1),(2*up,0),(2*f+1,0)]
            if f%2:
                cycle = [(e,1-d) for e,d in reversed(cycle)]
            out.write(f'{handle(f)} 1 0 4 ')
            for e,d in cycle:
                out.write(f'{handle(e)} {d} ')
        out.write(f'{2*n} ')
        for f in reversed(range(n)):
            for axis,v in enumerate(step(f)):
                out.write(f'{handle(2*f+axis)} {handle(f)} {handle(v)} ')
        out.write('\n')


def digest(path):
    with path.open('rb') as src:
        return hashlib.file_digest(src,'sha256').hexdigest()


def replay(command, source, path):
    # Collect each child's own high-water mark, including its parsing and transcript buffers.
    with source.open('rb') as stream, path.open('wb') as target, tempfile.TemporaryFile() as timer:
        with subprocess.Popen(command,stdin=stream,stdout=target,stderr=timer) as proc:
            _,status,usage = os.wait4(proc.pid,0)
            proc.returncode = os.waitstatus_to_exitcode(status)
            timer.seek(0)
            text = timer.read()
            if proc.returncode:
                raise ValueError((proc.returncode,text[:200]))
    scale = 1 if sys.platform=='darwin' else 1024
    return dict(sha256=digest(path),numbering_ms=int(text)/1.e6,peak_rss_bytes=usage.ru_maxrss*scale)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ('native','reference','report'):
        parser.add_argument(key,type=Path)
    parser.add_argument('--side',type=int,default=320)
    args = parser.parse_args()
    if args.side<3:
        parser.error('require at least three sites on each cycle')
    n = args.side**2
    with tempfile.TemporaryDirectory() as directory:
        folder = Path(directory)
        source,expected,output = [folder/k for k in ('grid','graph','output')]
        fixture(args.side,source,expected)
        result = dict(side=args.side,vertices=n,edges=2*n,faces=n,uses=4*n,input_sha256=digest(source))
        trials = {'reference':[],'native':[]}
        oracle = None
        for iteration in range(6):
            order = list(trials)
            if iteration%2:
                order.reverse()
            for key in order:
                trial = replay([getattr(args,key)],source,output)
                with output.open('rb') as stream:
                    if not stream.read(64).startswith(f'0 {n} '.encode()):
                        raise ValueError('unexpected rejection or face count')
                if oracle is None:
                    oracle = trial['sha256']
                if oracle!=trial['sha256']:
                    raise ValueError('numbering mismatch')
                if iteration:
                    trials[key].append(trial)
        for key, samples in trials.items():
            result[key] = dict(samples=samples,
                median_ms=statistics.median(t['numbering_ms'] for t in samples),
                median_rss_bytes=statistics.median(t['peak_rss_bytes'] for t in samples))
        result['connectivity'] = replay([args.native,'--connectivity'],source,output)
        result['expected_sha256'] = digest(expected)
        if result['connectivity']['sha256']!=result['expected_sha256']:
            raise ValueError('grid adjacency or sheet predicate mismatch')
        args.report.write_text(json.dumps(result,indent=2)+'\n')
        print({k:(result[k]['median_ms'],result[k]['median_rss_bytes']) for k in trials})


if __name__=='__main__':
    main()
