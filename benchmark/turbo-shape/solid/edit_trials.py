"""Compare deterministic face and edge edits in two independent kernel processes."""

import argparse
from collections import Counter
from concurrent.futures import ThreadPoolExecutor
from itertools import islice
import json
from math import isfinite
from pathlib import Path
import statistics
import subprocess
import sys


def measure(program, batch, mode):
    output = subprocess.run([program, f'--{mode}-trial'], input=batch, text=True, timeout=300,
                            capture_output=True)
    lines = output.stdout.splitlines()
    if output.returncode or len(lines) != batch.count('\n'):
        raise RuntimeError((program, len(lines), output.stderr[-800:]))
    if lines[0].split()[1:] != lines[1].split()[1:]:
        raise RuntimeError('unstable first edit')
    timing = next(line for line in output.stderr.splitlines() if line.startswith(f'{mode}_ns '))
    return lines[1:], int(timing.split()[1])/1e6


def errors(a, b):
    return [abs(a[0]/b[0]-1), abs(a[1]/b[1]-1), max(abs(x-y) for x, y in zip(a[2:], b[2:]))]


def batches(args, source, binaries, mode):
    """Keep a bounded queue of independent trials and merge them in fixture order."""
    size = 32 if args.jobs > 1 else 128

    def process(begin, rows):
        stream = ''.join(f'{j} {row}\n' for j, (_, row, _) in enumerate([rows[0], *rows]))
        answers = {}
        times = {key: [] for key in binaries}
        for iteration in range(args.runs):
            for key in list(binaries)[::(-1)**iteration]:
                lines, ms = measure(binaries[key], stream, mode)
                times[key].append(ms)
                if answers.setdefault(key, lines) != lines:
                    raise RuntimeError(('unstable', key, begin))
        return begin, rows, answers, times

    with ThreadPoolExecutor(max_workers=args.jobs) as pool:
        pending = []
        for begin in range(0, args.count, size):
            pending.append(pool.submit(process, begin, list(islice(source, size))))
            if len(pending) == 2*args.jobs:
                yield pending.pop(0).result()
        for job in pending:
            yield job.result()


def run(args, cases, seed, mode):
    binaries = {'cpp': args.local}
    if args.reference != '-':
        binaries['rust'] = args.reference
    peak = {key: [0.]*3 for key in binaries}
    if 'rust' in binaries:
        peak['pair'] = [0.]*3
    failures, differences, counts = Counter(), Counter(), Counter()
    witnesses = []
    totals = {key: [0.]*args.runs for key in binaries}
    source = cases(args.count, args.family)
    for begin, rows, answers, times in batches(args, source, binaries, mode):
        if args.jobs > 1 and begin % 256 == 0:
            print(f'{begin+len(rows)}/{args.count}', file=sys.stderr, flush=True)
        for key in binaries:
            totals[key] = [a+b for a, b in zip(totals[key], times[key])]
        for index, (name, data, expected) in enumerate(rows):
            counts[name] += 1
            values, topology = {}, {}
            for key in binaries:
                cols = answers[key][index].split()
                if int(cols[0]) != index+1:
                    raise RuntimeError('row mismatch')
                issue = None
                if len(cols) != 9:
                    issue = cols[1]
                else:
                    topology[key] = cols[1:4]
                    values[key] = list(map(float, cols[4:]))
                    if not all(map(isfinite, values[key])):
                        raise RuntimeError(('non-finite', key, begin+index))
                    err = errors(values[key], expected)
                    peak[key] = list(map(max, peak[key], err))
                    if not all(e < 1e-8 for e in err):
                        issue = 'measure'
                if issue:
                    failures[f'{key}/{name}/{issue}'] += 1
                    if len(witnesses) < 8:
                        witnesses.append([begin+index, key, data, expected, answers[key][index]])
            if len(values) == 2:
                if topology['cpp'] != topology['rust']:
                    differences[name] += 1
                err = errors(values['cpp'], values['rust'])
                peak['pair'] = list(map(max, peak['pair'], err))
                if not all(e < 1e-8 for e in err):
                    failures['pair/'+name] += 1
    report = dict(seed=seed, operations=args.count, families=counts, failures=failures,
                  metrics=['relative_area', 'relative_volume', 'absolute_centroid'],
                  maximum_error=peak, witnesses=witnesses)
    if 'rust' in binaries:
        report['topology_count_differences'] = differences
        if args.runs > 1 and not differences and not failures:
            report[mode+'_ms'] = totals
            report['ratio'] = statistics.median(totals['rust'])/statistics.median(totals['cpp'])
    return report


def main(description, names, cases, seed, mode):
    parser = argparse.ArgumentParser(description=description)
    parser.add_argument('reference', help='SolidCore binary or - for independent checks')
    parser.add_argument('local')
    parser.add_argument('output', type=Path)
    parser.add_argument('--count', type=int, default=1024)
    parser.add_argument('--family', choices=names)
    parser.add_argument('--runs', type=int, default=1)
    parser.add_argument('--jobs', type=int, default=1, help='concurrent correctness batches')
    args = parser.parse_args()
    if args.jobs > 1 and args.runs > 1:
        parser.error('timing requires one worker')
    if min(args.count, args.runs, args.jobs) < 1:
        parser.error('positive counts required')
    result = run(args, cases, seed, mode)
    text = json.dumps(result, indent=2, allow_nan=False)
    args.output.write_text(text+'\n')
    print(text)
    if result['failures']:
        raise SystemExit(1)
