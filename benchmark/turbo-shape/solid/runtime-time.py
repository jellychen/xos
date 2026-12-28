"""Measure the unobserved path with identical held boolean calls before and after stop support."""

import argparse
from hashlib import sha256
import json
from pathlib import Path
from statistics import median
import subprocess

import operations


def measure(rows, programs):
    """Validate all material properties before comparing complete output streams each round."""
    payload = ''.join(f'{i} {row[1]}\n' for i, row in rows.items()).encode()
    peak = operations.verify(rows, operations.run(programs['after'], rows))
    times = {name: [] for name in programs}
    expected = None
    for trial in range(10):
        order = list(programs)
        if trial % 2:
            order.reverse()
        for name in order:
            result = subprocess.run([programs[name]], input=payload, capture_output=True, check=True)
            if expected is None:
                expected = result.stdout
            if expected != result.stdout or expected.count(b'\n') != len(rows):
                raise ValueError(f'changed geometry from {name}')
            label, ns = result.stderr.split()
            if label != b'operation_ns':
                raise ValueError(result.stderr)
            if trial >= 2:
                times[name].append(int(ns))
    return dict(count=len(rows), input=sha256(payload).hexdigest(), output=sha256(expected).hexdigest(),
                max_scaled_error=peak, batches_ns=times,
                median_ns={name: median(series) for name, series in times.items()})


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('before', 'after', 'output'):
        parser.add_argument(name, type=Path)
    args = parser.parse_args()
    programs = dict(before=args.before, after=args.after)
    rows = {i: row for i, row in enumerate(operations.cases(4000), 1)
            if 10 <= int(row[1].split()[0]) <= 13}
    if len(rows) != 4000:
        raise ValueError('unexpected boolean count')
    report = measure(rows, programs)
    args.output.write_text(json.dumps(report, indent=2, sort_keys=True) + '\n')
    print(report['count'], report['median_ns'], report['max_scaled_error'])


if __name__ == '__main__':
    main()
