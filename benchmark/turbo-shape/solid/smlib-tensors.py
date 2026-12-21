"""Check existing tensor entry points against the pinned SMLib binary, without tolerances."""

import argparse
from array import array
import hashlib
import json
import math
from pathlib import Path
import statistics
import subprocess
import tempfile


def uniform(degree, count):
    return [0.] * degree + [i / (count-degree) for i in range(count-degree)] + [1.] * (degree+1)


def seam_source(path):
    """Mirror the asymmetric tensor cases in TensorEditChecks."""
    with path.open('w') as dst:
        for p in range(1, 17):
            q = 17-p
            n, m = (128, 129) if p == 3 else (p+4, q+5)
            print(n, m, p, q, 1, 1, file=dst)
            print(*uniform(p, n), file=dst)
            print(*uniform(q, m), file=dst)
            for j in range(m):
                for i in range(n):
                    w = ((i*7+j*3) % 11+1)/8
                    print(i*w, j*w, math.cos(i+j)*w, w, file=dst)
            print(.375, .375, file=dst)


def seam_samples(data, path):
    """Resample all source, inserted and split nets at exactly the same seam parameters."""
    values = array('d', data)
    cursor = 0
    stations = [i/16 for i in range(17)]
    with path.open('w') as dst:
        for p in range(1, 17):
            q = 17-p
            for axis in range(2):
                for _ in range(4):
                    knots = []
                    for _ in range(2):
                        count = int(values[cursor])
                        cursor += 1
                        knots.append(values[cursor:cursor+count])
                        cursor += count
                    n, m = len(knots[0])-p-1, len(knots[1])-q-1
                    u, v = (stations, [.375]) if axis else ([.375], stations)
                    print(n, m, p, q, len(u), len(v), file=dst)
                    print(*knots[0], file=dst)
                    print(*knots[1], file=dst)
                    for _ in range(n*m):
                        print(*values[cursor:cursor+4], file=dst)
                        cursor += 4
                    print(*u, file=dst)
                    print(*v, file=dst)
    if cursor != len(values):
        raise ValueError('unexpected control-net layout')


def seam_digests(data):
    """Compact per-degree, per-axis records for the standalone C++ smoke test."""
    bits = memoryview(data).cast('Q')
    if len(bits) != 32*4*17*18:
        raise ValueError('wrong seam sample count')
    records = []
    for block in range(32):
        value = 14695981039346656037
        for station in range(17):
            for shape in range(4):
                first = ((4*block+shape)*17+station)*18
                for word in bits[first:first+18]:
                    value = ((value ^ word)*1099511628211) & ((1 << 64)-1)
        records.append(f'0x{value:016x}')
    return records


def seam_error(data):
    """Keep the original independent shape tolerances separate from inter-library equality."""
    values = array('d', data)
    maxima = [0.]*4
    failures = []
    for block in range(32):
        for target in range(1, 4):
            for station in range(17):
                a = (block*4*17+station)*18
                b = a+target*17*18
                errors = [math.dist(values[a+k:a+k+3], values[b+k:b+k+3]) for k in (0, 3, 6, 12)]
                maxima = list(map(max, maxima, errors))
                if any(x >= y for x, y in zip(errors, (2e-12, 2e-10, 2e-10, 2e-8))):
                    failures.append(dict(degree_u=block//2+1, axis=block%2,
                                         target=('source', 'insert', 'left', 'right')[target],
                                         station=station, errors=errors))
    return dict(max_errors=maxima, checked=32*3*17, outside=failures)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ('data', 'native', 'smlib', 'output'):
        parser.add_argument(key, type=Path)
    parser.add_argument('--strict-shape', action='store_true', help='Also fail on any source-to-edit derivative drift above the original thresholds')
    args = parser.parse_args()
    result = dict(reference='NVIDIA USD BRep 3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5',
                  cases={}, unequal=0)
    with tempfile.TemporaryDirectory() as temp:
        root = Path(temp)

        def check(label, source, modes=('scalar', 'grid'), repeats=1):
            edits = modes == ('edits',)
            stride = {'point': 24, 'partials': 360, 'first': 72}.get(modes[0], 144)
            times = {}
            reference = None
            for name in ('smlib', *modes):
                output = root/'out'
                binary = args.smlib if name == 'smlib' else args.native
                mode = modes[0] if name == 'smlib' else name
                run = subprocess.run([binary, source, output, str(repeats), mode],
                                     capture_output=True, text=True, check=True)
                data = output.read_bytes()
                if not data or len(data) % 8 or not all(map(math.isfinite, memoryview(data).cast('d'))):
                    raise ValueError((name, label, 'invalid output'))
                if not edits:
                    rows = [r.split() for r in run.stdout.splitlines() if r.startswith('jet ')]
                    if not rows or sum(int(r[1])*int(r[2])*stride for r in rows) != len(data)*repeats:
                        raise ValueError((name, label, 'sample count'))
                    if repeats > 1:
                        times[name] = statistics.median(float(r[3]) for r in rows[1:])
                if name == 'smlib':
                    reference = data
                    summary = dict(doubles=len(data)//8, sha256=hashlib.sha256(data).hexdigest(),
                                   differences={})
                    result['cases'][label] = summary
                    continue
                if len(data) != len(reference):
                    raise ValueError((name, label, 'size mismatch'))
                unequal = 0
                if data != reference:
                    pairs = zip(memoryview(reference).cast('Q'), memoryview(data).cast('Q'))
                    unequal = sum(a != b for a, b in pairs)
                summary['differences'][name] = unequal
                result['unequal'] += unequal
            if times:
                summary['median_ms'] = times
            return reference

        source = args.data/'random.txt'
        check('random', source)
        check('random_edits', source, ('edits',))
        seam_source(root/'source')
        nets = check('seam_edits', root/'source', ('edits',))
        seam_samples(nets, root/'seams')
        reference = check('seams', root/'seams')
        for label, path in (('random', source), ('seams', root/'seams')):
            check(label+'_point', path, ('point', 'jet-point', 'grid-point'))
            check(label+'_first', path, ('first', 'grid-first'))
            check(label+'_partials', path, ('partials',))
        result['smlib_seam_drift'] = seam_error(reference)
        result['smlib_seam_digests'] = seam_digests(reference)
        for degree in (2, 3, 5, 8, 16):
            path = args.data/f'grid-{degree}.txt'
            check(f'grid_{degree}', path, repeats=6)
            check(f'grid_{degree}_point', path, ('point', 'jet-point', 'grid-point'), repeats=6)
            check(f'grid_{degree}_first', path, ('first', 'grid-first'))
            check(f'grid_{degree}_partials', path, ('partials',))
    args.output.write_text(json.dumps(result, indent=2, allow_nan=False)+'\n')
    print('bit differences', result['unequal'], 'SMLib seam tolerances exceeded',
          len(result['smlib_seam_drift']['outside']))
    if result['unequal'] or (args.strict_shape and result['smlib_seam_drift']['outside']):
        raise SystemExit(1)


if __name__ == '__main__':
    main()
