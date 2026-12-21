"""Compare N_BasisFindSpan and tensor evaluations around the end span threshold."""

import argparse
import hashlib
import json
import math
from pathlib import Path
import random
import struct
import subprocess
import tempfile

REFERENCE = 'NVIDIA USD BRep 3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5'
WIDTHS = {'spans': 0, 'point': 3, 'first': 9, 'grid-first': 9,
          'scalar': 18, 'grid': 18, 'partials': 45}


def axis(degree, case):
    """Probe both limits at a repeated break and sub-tolerance end spans."""
    widths = (2.**-44, math.nextafter(1.e-12, 0.), 1.e-12,
              math.nextafter(1.e-12, 1.), 2.**-38)
    lo = widths[case % len(widths)]
    hi = 1. - widths[(case // len(widths)) % len(widths)]
    repeat = 1 + case % degree
    knots = [0.] * (degree+1) + [lo, 2.*lo] + [.5]*repeat + [hi] + [1.] * (degree+1)
    return knots, [lo*.5, 0., lo, 2.*lo, math.nextafter(.5, 0.), .5,
                   math.nextafter(.5, 1.), hi, (1.+hi)*.5, 1.]


def generate(path, count, seed):
    rng = random.Random(seed)
    offsets = [0]
    with path.open('w') as f:
        for i in range(count):
            p, q = 1+i%16, 1+(i//16)%16
            u, x = axis(p, i//16)
            v, y = axis(q, i)
            nu, nv = len(u)-p-1, len(v)-q-1
            print(nu, nv, p, q, len(x), len(y), file=f)
            print(*u, *v, file=f)
            for j in range(nv):
                for k in range(nu):
                    w = rng.choice((.5, 1., 2.))
                    print(k*w, j*w, rng.uniform(-1., 1.)*w, w, file=f)
            print(*x, *y, file=f)
            offsets.append(f.tell())
    return offsets


def replay(exe, source, dest, mode, offsets, batch):
    """Keep a failed net as a status record and resume with the following net."""
    data = bytearray()
    failed = []
    start = 0
    while start+1 < len(offsets):
        path = source
        if start:
            path = source.with_suffix('.tail')
            with source.open('rb') as f:
                f.seek(offsets[start])
                path.write_bytes(f.read())
        status = subprocess.run([exe, path, dest, '1', mode], stdout=subprocess.DEVNULL)
        block = dest.read_bytes()
        if len(block) % batch or status.returncode not in (0, 4):
            raise ValueError((mode, start, status.returncode, len(block)))
        data.extend(block)
        start += len(block)//batch
        if not status.returncode:
            break
        if start+1 >= len(offsets):
            raise ValueError('failure after final fixture')
        failed.append(start)
        data.extend(bytes(batch))
        start += 1
    if len(data) != batch*(len(offsets)-1):
        raise ValueError('incomplete span comparison')
    return data, failed


def position_drift(points, jets, missing):
    """Measure disagreement between N_SrfEvalPt and the point inside N_SrfDerivs."""
    largest, outside, index, checked = 0., 0, None, 0
    for i, point in enumerate(struct.iter_unpack('=3d', points)):
        if i//100 in missing:
            continue
        error = math.dist(point, struct.unpack_from('=3d', jets, i*18*8))
        checked += 1
        outside += error > 1.e-9
        if error > largest:
            largest, index = error, i
    return dict(checked=checked, outside=outside, maximum=largest, index=index)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('native', type=Path)
    parser.add_argument('reference', type=Path)
    parser.add_argument('report', type=Path)
    parser.add_argument('--count', type=int, default=512)
    parser.add_argument('--seed', type=int, default=23617)
    parser.add_argument('--strict-shape', action='store_true', help='Fail on position drift above 1e-9')
    args = parser.parse_args()
    if args.count < 1:
        parser.error('positive count required')
    groups = {}
    with tempfile.TemporaryDirectory() as root:
        source, first, second = (Path(root)/name for name in ('nets', 'native', 'reference'))
        offsets = generate(source, args.count, args.seed)
        for mode, width in WIDTHS.items():
            size = 4 if not width else width*8
            items = 100 if width else 40
            a, local = replay(args.native, source, first, mode, offsets, items*size)
            b, oracle = replay(args.reference, source, second, mode, offsets, items*size)
            missing = set(oracle) | set(local)
            records = (args.count-len(missing))*items
            if width and any(not math.isfinite(t) for t, in struct.iter_unpack('=d', b)):
                raise ValueError((mode, 'non-finite reference'))
            different = sum(a[j:j+size] != b[j:j+size] for j in range(0, len(b), size)
                            if j//(items*size) not in missing)
            if mode == 'point':
                positions = b
                point_failures = set(oracle)
            if mode == 'scalar':
                drift = position_drift(positions, b, point_failures | set(oracle))
            groups[mode] = dict(records=records, different=different, failed=local, reference_failed=oracle,
                                native_sha256=hashlib.sha256(a).hexdigest(),
                                reference_sha256=hashlib.sha256(b).hexdigest())
            print(mode, records, different, local, oracle)
        report = dict(reference=REFERENCE, count=args.count, seed=args.seed, groups=groups,
                      reference_position_drift=drift,
                      input_sha256=hashlib.sha256(source.read_bytes()).hexdigest())
    args.report.write_text(json.dumps(report, indent=2)+'\n')
    print('reference position drift', drift)
    if args.strict_shape and drift['outside']:
        raise SystemExit(1)
    if any(row['different'] or row['failed'] != row['reference_failed'] for row in groups.values()):
        raise SystemExit(1)


if __name__ == '__main__':
    main()
