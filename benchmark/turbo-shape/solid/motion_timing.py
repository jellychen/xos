"""Measure the native swept-volume calls after checking every output against the oracle."""

import argparse
import json
from math import isfinite
from pathlib import Path
from statistics import median
import subprocess

from motions import NAMES, SEED, cases, errors


def batch(exe, group):
    warmup = '0 '+group[0][0].split(' ', 1)[1]
    text = warmup+'\n'+''.join(row+'\n' for row, _ in group)
    run = subprocess.run([exe, '--motion-trial'], input=text, capture_output=True,
                         text=True, check=True, timeout=300)
    lines = run.stdout.splitlines()
    if len(lines) != len(group)+1 or lines[0].split()[1:] != lines[1].split()[1:]:
        raise RuntimeError('startup or missing data')
    for (row, ideal), output in zip(group, lines[1:]):
        fields = output.split()
        if len(fields) != 9 or row.split()[0] != fields[0]:
            raise RuntimeError((row, output))
        values = list(map(float, fields[4:]))
        if not all(map(isfinite, values)) or max(errors(values, ideal)) > 1.e-7:
            raise RuntimeError((row, ideal, values))
    elapsed = next(line.split()[1] for line in run.stderr.splitlines()
                   if line.startswith('motion_ns '))
    return int(elapsed)/1.e6, lines[1:]


def measure(args):
    report = dict(seed=SEED, cases_per_group=32, repeats=5, timings={})
    samples = list(cases(32*len(NAMES)))
    for index, name in enumerate(NAMES):
        inputs = samples[index::len(NAMES)]
        programs = dict(cpp=args.local, rust=args.reference)
        totals = {k: [] for k in programs}
        rows = {}
        for repeat in range(5):
            for key in list(programs)[::(-1)**repeat]:
                time, output = batch(programs[key], inputs)
                if rows.setdefault(key, output) != output:
                    raise RuntimeError('unstable measurements')
                totals[key].append(time)
        different = 0
        for left, right in zip(rows['cpp'], rows['rust']):
            a, b = left.split(), right.split()
            different += a[1:4] != b[1:4]
            if max(errors(list(map(float, a[4:])), list(map(float, b[4:])))) > 1.e-7:
                raise RuntimeError((left, right))
        times = {k: median(v) for k, v in totals.items()}
        report['timings'][name] = dict(ms=totals, median_ms=times, topology_differences=different)
        print(name, times, different, flush=True)
    args.output.write_text(json.dumps(report, indent=2, allow_nan=False)+'\n')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('reference')
    parser.add_argument('local')
    parser.add_argument('output', type=Path)
    measure(parser.parse_args())
