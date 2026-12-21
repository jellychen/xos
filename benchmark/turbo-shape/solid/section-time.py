"""Time validated native queries in rotated order. Parsing and printing are outside the timers."""

import argparse
import json
import math
from pathlib import Path
from statistics import median
import subprocess

from sections import NAMES, SEED, cases

OPS = (0, 3, 7)
BATCH = 16


def encode(rows):
    return ''.join(' '.join(map(str, row)) + '\n' for row in rows).encode()


def matches(a, b):
    return bool(a) and len(a) == len(b) and all(
        math.isfinite(x) and math.isfinite(y) and abs(x-y) <= 1.e-8 * max(1., abs(x), abs(y))
        for x, y in zip(a, b))


def witnesses(program, data, count):
    records = subprocess.check_output([program, '--section-trial'], input=data)
    queries = {}
    for line in records.splitlines():
        i, op, *values = line.split()
        key = int(i), int(op)
        if key[1] in OPS:
            if key in queries:
                raise ValueError(f'duplicate query {key}')
            queries[key] = list(map(float, values))
    if len(queries) != count * len(OPS):
        raise ValueError('missing comparison data')
    return queries


def validated(programs, rows):
    data = encode(rows)
    answers = {k: witnesses(p, data, len(rows)) for k, p in programs.items()}
    good = set(range(len(rows)))
    for i in range(len(rows)):
        for op in OPS:
            results = [records[i, op] for records in answers.values()]
            if 'before' in answers:
                a, b = answers['before'][i, op], answers['candidate'][i, op]
                if (a or b) and not matches(a, b):
                    raise ValueError(f'optimization changed query {i} {NAMES[op]}')
            if any(not matches(a, b) for a in results for b in results):
                good.discard(i)
    if not good:
        raise ValueError('empty common input set')
    return [rows[i] for i in sorted(good)]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('reference', type=Path)
    parser.add_argument('candidate', type=Path)
    parser.add_argument('output', type=Path)
    parser.add_argument('--before', type=Path)
    parser.add_argument('--count', type=int, default=1024)
    parser.add_argument('--rounds', type=int, default=7)
    args = parser.parse_args()
    programs = {'reference': args.reference, 'candidate': args.candidate}
    if args.before:
        programs['before'] = args.before
    rows = validated(programs, list(cases(args.count)))
    data = encode(rows)
    calls = BATCH * len(rows)
    order = list(programs)
    sums = None
    times = {name: [] for name in order}
    times['native_reference'] = []
    for round_id in range(args.rounds + 1):
        for name in order:
            output = subprocess.check_output([programs[name], '--section-time'], input=data)
            actual = [list(map(float, line.split())) for line in output.splitlines()]
            fields = 7 if name == 'reference' else 5
            if ([a[0] for a in actual] != [row[0] for row in rows] or
                    any(len(a) != fields for a in actual)):
                raise ValueError('invalid timing records')
            checks = [a[-1] for a in actual]
            if sums is not None and not matches(checks, sums):
                raise ValueError('inconsistent timing checksums')
            sums = checks
            if round_id:
                times[name].append([sum(a[j] for a in actual) / calls for j in (1, 2, 3)])
                if name == 'reference':
                    times['native_reference'].append([sum(a[j] for a in actual) / calls for j in (4, 5)])
        order = order[1:] + order[:1]
    report = dict(seed=SEED, inputs=args.count, common=len(rows), calls_per_round=calls,
                  rounds=args.rounds, operations={})
    for j, op in enumerate(OPS):
        ns = {name: [round(a[j], 2) for a in trials] for name, trials in times.items()
              if j < len(trials[0])}
        med = {name: median(numbers) for name, numbers in ns.items()}
        ratios = {key: round(v/med['candidate'], 3) for key, v in med.items() if key != 'candidate'}
        report['operations'][NAMES[op]] = dict(ns_per_call=ns, median_ns=med, speedup=ratios)
        print(len(rows), NAMES[op], med, ratios)
    args.output.write_text(json.dumps(report, indent=2, allow_nan=False) + '\n')


if __name__ == '__main__':
    main()
