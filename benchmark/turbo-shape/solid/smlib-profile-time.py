"""Time alternating replays after verifying the reference record on every run."""

import argparse
import hashlib
import json
from pathlib import Path
import runpy
import statistics
import subprocess
import tempfile
import time

HERE = Path(__file__).resolve().parent


def compare(commands, invoke, expected, repeats):
    measurements = {key: [] for key in commands}
    for i in range(repeats+1):
        order = list(commands)
        if i % 2:
            order.reverse()
        for key in order:
            elapsed, data = invoke(commands[key])
            if hashlib.sha256(data).hexdigest() != expected[key]:
                raise ValueError('output mismatch for '+key)
            if i:
                measurements[key].append(elapsed)
    return {key: dict(ms=values, median_ms=statistics.median(values))
            for key,values in measurements.items()}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ('property','cubic','references','output'):
        parser.add_argument(key,type=Path)
    parser.add_argument('--repeats',type=int,default=7)
    args = parser.parse_args()
    if args.repeats < 3:
        parser.error('at least three timed batches required')
    results = {}
    refs = args.references
    with tempfile.TemporaryDirectory() as directory:
        source = Path(directory)/'inputs'
        target = Path(directory)/'outputs'
        for name in ('properties','cubic'):
            filename = f'smlib-{name}-base.json'
            baseline = json.loads((HERE/'results/release'/filename).read_text())
            module = runpy.run_path(str(HERE/f'smlib-{name}.py'))
            rows = module['cases'](baseline['seed'],baseline['count'])
            if name == 'properties':
                source.write_bytes(b''.join(row[-1] for row in rows))
                commands = dict(reference=[refs/'smlib-properties'],native=[args.property])

                def invoke(cmd):
                    ns = subprocess.check_output([*cmd,source,target],timeout=120)
                    return float(ns)/1.e6,target.read_bytes()
            else:
                source.write_bytes(b''.join(module['POLYGON'].pack(*row) for _,row in rows))
                commands = dict(smlib=[refs/'smlib-cubic'],native=[args.cubic],
                                rust=[refs/'cubic-reference'],checked=[args.cubic,'--checked'])

                def invoke(cmd):
                    with source.open('rb') as stream:
                        start = time.perf_counter_ns()
                        data = subprocess.check_output(cmd,stdin=stream,timeout=120)
                        return (time.perf_counter_ns()-start)/1.e6,data
            if hashlib.sha256(source.read_bytes()).hexdigest() != baseline['input_sha256']:
                raise ValueError('fixture drift')
            expected = {key: baseline[key+'_sha256'] for key in commands}
            times = compare(commands,invoke,expected,args.repeats)
            results[name] = dict(baseline=filename,times=times)
            print(name,{key: v['median_ms'] for key,v in times.items()})
    args.output.write_text(json.dumps(results,indent=2)+'\n')


if __name__ == '__main__':
    main()
