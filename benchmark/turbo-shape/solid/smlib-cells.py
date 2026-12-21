"""Compare the ordered SMLib surface cache leaves and line bounds with the native kernel."""

import argparse
from collections import Counter
import hashlib
import json
import math
from pathlib import Path
import struct
import subprocess
import tempfile


RECORD = struct.Struct('=37d')
REVISION = '3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5'


def roof(path):
    with path.open('w') as dst:
        print('3 3 2 2 1 1', file=dst)
        print('0 0 0 1 1 1\n0 0 0 1 1 1', file=dst)
        for j in range(3):
            for i in range(3):
                print(2*i, 1.5*j, 4 if i == j == 1 else 2, 1, file=dst)
        print('.5 .5', file=dst)


def evaluate(exe, source, output):
    run = subprocess.run([exe, source, output, '1', 'cells'], check=True,
                         capture_output=True, text=True)
    counts = [int(row.split()[1]) for row in run.stdout.splitlines() if row.startswith('cells ')]
    if not counts or min(counts) <= 0 or output.stat().st_size != sum(counts)*RECORD.size:
        raise ValueError((exe, source, 'invalid leaf count'))
    return counts


def compare(args, root, source):
    reference, native = root/'reference', root/'native'
    counts = evaluate(args.smlib, source, reference)
    actual = evaluate(args.native, source, native)
    digest = hashlib.sha256()
    mismatches = Counter()
    example = None
    hits = 0
    if counts != actual:
        raise ValueError((source, 'per-surface leaf counts differ'))
    with reference.open('rb') as left, native.open('rb') as right:
        for index, count in enumerate(counts):
            size = count * RECORD.size
            expected, received = left.read(size), right.read(size)
            digest.update(expected)
            if not all(map(math.isfinite, memoryview(expected).cast('d'))):
                raise ValueError((source, index, 'nonfinite reference'))
            for row in RECORD.iter_unpack(expected):
                hits += sum(row[k] != row[k+1] for k in range(25, 37, 2))
            if expected == received:
                continue
            pairs = zip(memoryview(expected).cast('Q'), memoryview(received).cast('Q'))
            for i, (a, b) in enumerate(pairs):
                if a != b:
                    record, field = divmod(i, 37)
                    mismatches[field] += 1
                    if example is None:
                        example = dict(surface=index, leaf=record, field=field,
                                       expected=hex(a), actual=hex(b))
    return dict(surfaces=len(counts), leaves=sum(counts), clips=6*sum(counts), hits=hits,
                doubles=sum(counts)*37, sha256=digest.hexdigest(),
                different_fields=dict(mismatches), first_difference=example)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ('data', 'native', 'smlib', 'output'):
        parser.add_argument(key, type=Path)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as directory:
        root = Path(directory)
        roof(root/'roof')
        cases = dict(roof=compare(args, root, root/'roof'),
                     random=compare(args, root, args.data/'random.txt'))
    result = dict(reference=REVISION, cases=cases)
    args.output.write_text(json.dumps(result, indent=2, allow_nan=False)+'\n')
    print(json.dumps(result))
    if cases['roof']['leaves'] != 8 or any(case['different_fields'] for case in cases.values()):
        raise SystemExit(1)


if __name__ == '__main__':
    main()
