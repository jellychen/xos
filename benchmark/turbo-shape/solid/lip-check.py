"""Compare lip measurements against separate, pinned SMLib primitive and merge calls."""

import argparse
from concurrent.futures import ThreadPoolExecutor
import csv
import hashlib
import itertools
import math
from pathlib import Path
import subprocess


def inputs():
    """Cover overhangs on both end planes, both trim orientations and six stock radii."""
    cases = []
    for r, round_stock, outside, bottom, over in itertools.product(
        (20, 30, 35, 40, 45, 50), range(2), range(2), range(2), range(2)
    ):
        cases.append((len(cases), round_stock, outside, bottom, r, 4, 20, 6 if over else 2, 4))
    return cases


def invoke(exe, rows):
    """Refuse a missing, out-of-order or unmeasurable result."""
    request = ''.join(' '.join(map(str, row)) + '\n' for row in rows)
    lines = subprocess.check_output([exe], input=request, text=True, timeout=120).splitlines()
    for case, line in zip(rows, lines, strict=True):
        fields = line.split()
        if len(fields) != 7 or int(fields[0]) != case[0] or fields[1] != 'closed':
            raise ValueError((case, line))
    return lines


def compare(args):
    """Keep all topology differences visible, including SMLib's merged wall seams."""
    rows = inputs()
    with ThreadPoolExecutor(max_workers=2) as pool:
        original = pool.submit(invoke, args.smlib, rows)
        local = invoke(args.kernel, rows)
    data = []
    for case, before, after in zip(rows, original.result(), local, strict=True):
        a, b = before.split()[2:], after.split()[2:]
        errors = []
        for x, y in zip(map(float, a[3:]), map(float, b[3:]), strict=True):
            if not (math.isfinite(x) and math.isfinite(y) and x > 0 and y > 0):
                raise ValueError((case, before, after))
            errors.append(abs(x-y)/x)
        if max(errors) > 1e-8:
            raise ValueError((case, before, after, errors))
        data.append((*case, *a, *b, int(a[:3] == b[:3]), *errors))

    if args.csv:
        with args.csv.open('w', newline='') as out:
            writer = csv.writer(out, lineterminator='\n')
            measures = ('vertices', 'edges', 'faces', 'area', 'volume')
            writer.writerow(('id', 'round', 'outside', 'bottom', 'radius', 'gap', 'height',
                             'width', 'rise', *(f'smlib_{k}' for k in measures),
                             *(f'local_{k}' for k in measures), 'same_counts',
                             'area_relative', 'volume_relative'))
            writer.writerows(data)
    print('rows', len(rows), 'same_counts', sum(row[-3] for row in data),
          'max_area_relative', max(row[-2] for row in data),
          'max_volume_relative', max(row[-1] for row in data))
    for name, lines in (('smlib', original.result()), ('kernel', local)):
        print(name, hashlib.sha256(('\n'.join(lines) + '\n').encode()).hexdigest())


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('kernel', type=Path)
    parser.add_argument('smlib', type=Path)
    parser.add_argument('--csv', type=Path)
    compare(parser.parse_args())
