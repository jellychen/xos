"""Replay the original affine subset, an independent seed and boundary banded systems."""

import argparse
from collections import Counter
import hashlib
import itertools
import json
import math
from pathlib import Path
import random
import runpy
import struct
import subprocess
import sys

REFERENCE = 'NVIDIA USD BRep 3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5'
AFFINE = runpy.run_path(str(Path(__file__).with_name('affine.py')))
SEED = 85171


def holdout():
    rng = random.Random(SEED)
    for i in range(80000):
        n = rng.randint(1, 32)
        band = rng.randint(0, min(n+2, 16))
        yield AFFINE['record'](i, 2, *AFFINE['system'](rng, n, band, i % 19))


def boundaries():
    lo, hi = sys.float_info.min, sys.float_info.max
    cases = [
        ((1, 0, 1.e-9, [1.], [0.]), [0.]),
        ((1, 0, 1.e-9, [1.], [-0.]), [-0.]),
        ((1, 0, 5.e-10, [1.], [lo]), None),
        ((1, 0, 2.e-9, [1.], [hi]), None),
        ((1, 0, 1.e-9, [1.], [lo]), [lo]),
        ((1, 0, 1.e-9, [1.], [hi]), [hi]),
        ((2, 0, 1.e-9, [1., 1.e-9], [1., 1.e-9]), [1., 1.]),
        ((2, 0, 1.e-9, [1., math.nextafter(1.e-9, 0.)], [1., 1.]), None),
        ((2, 1, 1.e-9, [0., 1., 1., 1., 1., 0.], [0., 0.]), None),
        ((2, 1, 1.e-9, [11., 2., 1., 1., 2., -9.], [5., 4.]), [2., 1.]),
        ((1, 2, 1.e-9, [-1., 1., 1., 1., 1.], [-3.]), [-3.]),
    ]
    for i, (args, solution) in enumerate(cases):
        yield AFFINE['record'](i, 2, args, dict(solve_banded=solution))


def packed(values):
    if values is None:
        return struct.pack('=I', 0)
    return struct.pack(f'=I{len(values)}d', len(values), *values)


def compare(native, reference, cases):
    source, left, right = (hashlib.sha256() for _ in range(3))
    counts = Counter()
    errors = []
    while batch := list(itertools.islice(cases, 256)):
        mine = AFFINE['run'](native, batch)
        theirs = AFFINE['run'](reference, batch)
        for row, (_, _, result), (_, _, original) in zip(batch, mine, theirs, strict=True):
            index, _, inputs, expected, data = row
            source.update(data)
            x, y = result['solve_banded'], original['solve_banded']
            a, b = packed(x), packed(y)
            left.update(a)
            right.update(b)
            counts['total'] += 1
            counts['rejected' if x is None else 'solved'] += 1
            if a != b:
                counts['different'] += 1
            invalid = (not AFFINE['close'](x, expected['solve_banded']) or
                       any(AFFINE['audit'](2, inputs, result)))
            if invalid:
                counts['audit_failed'] += 1
            if (invalid or a != b) and len(errors) < 8:
                errors.append(dict(index=index, native=x, reference=y, invalid=invalid))
    return dict(counts=counts, examples=errors, input_sha256=source.hexdigest(),
                native_sha256=left.hexdigest(), reference_sha256=right.hexdigest())


def matrices():
    rng = random.Random(14591)
    for i in range(20000):
        n = rng.randint(1, 48)
        band = rng.randint(0, 16)
        width = band*2+1
        values = [rng.uniform(-1., 1.) for _ in range(n*width)]
        if i % 5 == 0:
            for j in range(band, len(values), width):
                values[j] += width
        elif i % 5 == 1:
            values[band] = rng.choice([0., 1.e-9, -1.e-9, math.nextafter(1.e-9, 0.)])
        elif i % 5 == 2:
            start = width*rng.randrange(n)
            values[start:start+width] = [0.]*width
        yield struct.pack(f'=II{len(values)}d', n, band, *values), 1+8*len(values)


def divisions():
    lo, hi = sys.float_info.min, sys.float_info.max
    values = [0., math.ulp(0.), math.nextafter(lo, 0.), lo, math.nextafter(lo, 1.),
              2*lo, .5, math.nextafter(1., 0.), 1., math.nextafter(1., 2.),
              2., hi*.5, math.nextafter(hi, 0.), hi]
    signed = values+[-x for x in values]
    for x, y in itertools.product(signed, repeat=2):
        yield struct.pack('=II2d', 0, 0, x, y), 1


def raw(native, reference, cases):
    source, left, right = (hashlib.sha256() for _ in range(3))
    counts, examples = Counter(), []
    while batch := list(itertools.islice(cases, 512)):
        data = b''.join(value for value, _ in batch)
        source.update(data)
        a, b = (subprocess.check_output([exe, '--factors'], input=data) for exe in (native, reference))
        left.update(a)
        right.update(b)
        start = 0
        for _, size in batch:
            end = start+size
            if a[start:end] != b[start:end]:
                if len(examples) < 8:
                    examples.append(counts['total'])
                counts['different'] += 1
            counts['total'] += 1
            counts['accepted' if a[start] else 'rejected'] += 1
            start = end
        if start != len(a) or start != len(b):
            raise ValueError('invalid factor stream')
    return dict(counts=counts, examples=examples, input_sha256=source.hexdigest(),
                native_sha256=left.hexdigest(), reference_sha256=right.hexdigest())


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('native', type=Path)
    parser.add_argument('reference', type=Path)
    parser.add_argument('native_factors', type=Path)
    parser.add_argument('reference_factors', type=Path)
    parser.add_argument('report', type=Path)
    args = parser.parse_args()
    report = dict(reference=REFERENCE, affine_seed=AFFINE['SEED'], holdout_seed=SEED, cases={})
    for group, cases in [('divisions', divisions()), ('matrices', matrices())]:
        result = raw(args.native_factors, args.reference_factors, cases)
        report['cases'][group] = result
        print(group, result['counts'], flush=True)
    initial = (row for row in AFFINE['cases'](100000) if row[1] == 2)
    for group, cases in [('affine', initial), ('boundaries', boundaries()), ('holdout', holdout())]:
        result = compare(args.native, args.reference, cases)
        report['cases'][group] = result
        print(group, result['counts'], flush=True)
    args.report.write_text(json.dumps(report, indent=2, allow_nan=False)+'\n')
    if any(case['examples'] for case in report['cases'].values()):
        raise SystemExit(1)


if __name__ == '__main__':
    main()
