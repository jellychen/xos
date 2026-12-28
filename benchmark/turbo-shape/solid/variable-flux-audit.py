"""Check the reference UV joins independently of the reconstructed UV curves."""
import argparse
import csv
from collections import Counter
from io import BytesIO
from pathlib import Path
import runpy
import struct

PAIR = runpy.run_path(str(Path(__file__).with_name('variable-flux-pair.py')))


def endpoints(record):
    """Only clamped polynomial trim endpoints coincide with their end control points."""
    n, degree = struct.unpack_from('II', record)
    knots = struct.unpack_from(f'{n+degree+1}d', record, 8)
    if knots[0] != knots[degree] or knots[-1] != knots[n]:
        raise ValueError('Unclamped trim')
    return (struct.unpack_from('dd', record, len(record)-24*n),
            struct.unpack_from('dd', record, len(record)-24))


def gap(measurement):
    stream = BytesIO(measurement)
    PAIR['uses'](stream)
    PAIR['read'](stream, 56)
    joins = [endpoints(PAIR['curve'](stream)) for _ in range(PAIR['number'](stream))]
    if len(stream.read()) != 16:
        raise ValueError('Unexpected integral record')
    return max(abs(a-b)/(1.e-12*(1.+max(abs(a),abs(b))))
               for i, (start, _) in enumerate(joins)
               for a, b in zip(joins[i-1][1], start))


def check_face(row, bad, measured, ratio, key):
    """Require the native valid closed subset and refuse every unsafe or open reference."""
    if bad:
        if row['integrated'] or row['projected']:
            raise ValueError(('Unsafe chart accepted', key))
        return
    if any(row[field] != '1' for field in ('projected', 'polygon', 'box', 'domain', 'net')):
        raise ValueError(('Changed physical chart', key))
    if not measured:
        if row['integrated']:
            raise ValueError(('Missing reference integral', key))
        return
    if ratio > 1.:
        if row['closed'] != '0' or row['integrated'] != '0':
            raise ValueError(('Open reference accepted', key))
        return
    if (any(row[field] != '1' for field in ('closed', 'oriented', 'integrated')) or
            float(row['area_delta']) != 0. or float(row['volume_delta']) != 0.):
        raise ValueError(('Closed reference mismatch', key))


def audit(source, rows, output, strict=False):
    counts = Counter()
    differences = []
    population = Counter()
    output.writerow(['seed', 'id', 'band', 'reference_gap_ratio'])
    for i, (faces, measures) in enumerate(PAIR['models'](source)):
        for j, (_, bad, _, _, _, net) in enumerate(faces):
            row = next(rows)
            key = [f'0x5EED03{1+i//1024}', str(i % 1024), str(j)]
            measurement = measures.pop(net, None)
            if ([row[k] for k in ('seed', 'id', 'band')] != key or
                    int(row['unsafe']) != bad or int(row['measured']) != bool(measurement)):
                raise ValueError(('Mismatched record', key))
            ratio = gap(measurement) if not bad and measurement else None
            population[bad, bool(measurement)] += 1
            if strict:
                check_face(row, bad, measurement, ratio, key)
            if not bad and row['polygon'] != '1':
                differences.append(key)
            if bad or not measurement:
                continue
            counts[row['closed'], ratio > 1.] += 1
            if row['closed'] == '0' or ratio > 1.:
                output.writerow(key + [format(ratio, '.17g')])
        if measures:
            raise ValueError('Unused measurement')
    if next(rows, None) is not None:
        raise ValueError('Trailing faces')
    if strict and population != Counter({(False, False): 3, (False, True): 3866,
                                        (True, False): 1, (True, True): 150}):
        raise ValueError(('Changed sample set', population))
    if strict and counts != Counter({('1', False): 3742, ('0', True): 124}):
        raise ValueError(('Changed measured population', counts))
    print('First control polygon differences', len(differences), differences[:5])
    print('Local closure and reference gap over limit', counts)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('inputs', 'replay', 'report'):
        parser.add_argument(name, type=Path)
    parser.add_argument('--strict', action='store_true')
    args = parser.parse_args()
    with args.inputs.open('rb') as src, args.replay.open() as data, args.report.open('w') as out:
        audit(src, csv.DictReader(data), csv.writer(out, lineterminator='\n'), args.strict)
