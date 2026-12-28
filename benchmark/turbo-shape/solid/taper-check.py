"""Replay tapered ledges against versioned SolidCraft laws and SMLib mass properties."""

import argparse
import csv
import hashlib
import math
from pathlib import Path
import subprocess

RESULTS = Path(__file__).resolve().parent / 'results/release/taper.csv'
FIELDS = ['width', 'radius', 'start', *(f'r{i}' for i in range(11)),
          'solidcore_volume', 'smlib_area', 'smlib_volume', 'area', 'volume']


def rows(path, digest):
    """Require complete reference data from the pinned sources."""
    data = path.read_bytes()
    if hashlib.sha256(data).hexdigest() != digest:
        raise ValueError(f'Unexpected reference result {path}')
    return [line.split() for line in data.decode().splitlines()]


def sources(rust, native):
    """Keep native status and mass checks separate from the control law."""
    laws = rows(rust, '7c13da79f660d92526d00485c98f8e36b0a1e07120384ef0ed3050bd0c1cf732')
    solids = rows(native, '5c5b8bdff8f724251ec409dbb87a8d4be848cde6ca8034b534f4d44d2ca51b8c')
    for law, result in zip(laws, solids, strict=True):
        if len(law) != 15 or len(result) != 19 or law[:3] != result[:3]:
            raise ValueError('Incompatible ledge rows')
        if result[3:8] != ['in', 'closed', '16', '24', '10'] or result[10:17] != [
                'start', '0', 'out', 'closed', '18', '27', '11']:
            raise ValueError(result)
        if not 0 < float(result[-1]) < float(result[9]):
            raise ValueError('Invalid SMLib volume')
        yield list(map(float, law + result[-2:]))


def compare(local, reference, strict):
    """Check every oriented radius and return measurements without hiding mismatches."""
    output = subprocess.check_output([local, '--compare'], text=True, timeout=120)
    samples = [list(map(float, line.split())) for line in output.splitlines()]
    if len(samples) != 64:
        raise ValueError('Incomplete taper stream')
    errors = [[], []]
    table = []
    for i, (current, expected) in enumerate(zip(samples, reference, strict=True), 1):
        if len(current) != 16 or current[:14] != expected[:14] or not all(map(math.isfinite, current)):
            raise ValueError(f'Law or station mismatch in case {i}')
        if len(expected) == len(FIELDS) and current[-2:] != expected[-2:]:
            raise ValueError(f'Local mass changed in case {i}')
        for values, actual, target in zip(errors, current[-2:], expected[15:17], strict=True):
            values.append(abs(actual - target) / target)
        table.append(expected[:17] + current[-2:])
    for label, values in zip(('area', 'volume'), errors, strict=True):
        print(label, 'different', sum(v > 0 for v in values), 'max_relative',
              max(values), 'case', values.index(max(values)) + 1)
    print('laws', len(samples), 'controls', 11 * len(samples))
    if strict and any(any(values) for values in errors):
        raise SystemExit('The final solids differ from SMLib')
    return table


def main():
    """Replay locally or generate a new record from two independent streams."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('local', type=Path)
    parser.add_argument('--reference', type=Path, nargs=2, metavar=('RUST', 'SMLIB'))
    parser.add_argument('--csv', type=Path)
    parser.add_argument('--strict', action='store_true', help='Require exact SMLib areas and volumes')
    args = parser.parse_args()
    if args.reference:
        reference = list(sources(*args.reference))
    else:
        with RESULTS.open(newline='') as stream:
            reader = csv.reader(stream)
            if next(reader) != FIELDS:
                raise ValueError('Invalid reference columns')
            reference = [list(map(float, row)) for row in reader]
    table = compare(args.local, reference, args.strict)
    if args.csv:
        if args.csv.resolve() == RESULTS.resolve():
            raise ValueError('Use a new path for the candidate CSV')
        with args.csv.open('w', newline='') as stream:
            writer = csv.writer(stream, lineterminator='\n')
            writer.writerow(FIELDS)
            writer.writerows(table)


if __name__ == '__main__':
    main()
