"""Replay the original 1024 roof crossing checks in SMLib and retain analytic failures."""

import argparse
from collections import Counter
import hashlib
import json
import math
from pathlib import Path
import struct
import subprocess


def read_hits(fields):
    values = list(map(float, fields))
    if len(values) % 3 or not all(map(math.isfinite, values)):
        raise ValueError(fields)
    return values


def analytic(width, hits):
    return len(hits) == 6 and all(
        abs(hits[k] - width*u) < 1.e-10 and
        math.hypot(hits[k+1]-u, hits[k+2]-.5) < 1.e-10
        for k, u in ((0, .25), (3, .75)))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ('native', 'smlib', 'output'):
        parser.add_argument(key, type=Path)
    parser.add_argument('--strict-shape', action='store_true')
    args = parser.parse_args()
    rows = subprocess.check_output([args.native, '--roof-lines'], text=True).splitlines()
    if len(rows) != 1024:
        raise ValueError(len(rows))
    data, widths, actual = [], [], []
    for i, line in enumerate(rows):
        fields = line.split()
        if int(fields[0]) != i or len(fields) < 36 or int(fields[35])*3 != len(fields)-36:
            raise ValueError(line)
        data.append(' '.join([fields[0], *fields[2:35]])+'\n')
        widths.append(float(fields[1]))
        actual.append(read_hits(fields[36:]))
    raw = ''.join(data)
    expected = subprocess.check_output([args.smlib, '--roof-lines'], input=raw, text=True)
    answers = expected.splitlines()
    if len(answers) != len(actual):
        raise ValueError(len(answers))
    digest = hashlib.sha256()
    different, misses, original_misses, counts = [], [], [], Counter()
    for i, line in enumerate(answers):
        key, *fields = line.split()
        if int(key) != i:
            raise ValueError(line)
        ref = read_hits(fields)
        counts[len(ref)//3] += 1
        a, b = (struct.pack('<I'+'d'*len(v), len(v), *v) for v in (ref, actual[i]))
        digest.update(a)
        if a != b:
            different.append(i)
        if not analytic(widths[i], ref):
            original_misses.append(i)
        if not analytic(widths[i], actual[i]):
            misses.append(i)
    report = dict(reference='NVIDIA USD BRep 3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5',
                  method='SmSurface::GlobalLineIntersect', mode='--roof-lines', count=len(rows),
                  tolerance=1.e-5, threshold=1.e-10, hit_counts=counts, different=different,
                  native_shape_failures=misses, reference_shape_failures=original_misses,
                  input_sha256=hashlib.sha256(raw.encode()).hexdigest(), sha256=digest.hexdigest())
    args.output.write_text(json.dumps(report, indent=2, allow_nan=False)+'\n')
    print('reference', counts, 'different', len(different), 'analytic failures', len(misses))
    if different or (args.strict_shape and (misses or original_misses)):
        raise SystemExit(1)


if __name__ == '__main__':
    main()
