"""Compare cylinder face integrals with unmodified SMLib and isolate contact-trace rounding."""

from concurrent.futures import ThreadPoolExecutor
from functools import reduce
from hashlib import sha256
from math import dist, isfinite
from operator import add
from pathlib import Path
import argparse
import json
import struct

import blends
import operations
import rails


def bits(values):
    return struct.pack(f'{len(values)}d', *values)


def decode(line, key, count):
    index, n, scale, *fields = line.split()
    if int(index) != key or int(n) != count or len(fields) != 26*(count+1):
        raise ValueError(('integral layout', index, n, count))
    values = list(map(float, fields))
    if not all(map(isfinite, values)) or not 0. < float(scale) < float('inf'):
        raise ValueError(('nonfinite property', key))
    parts = [values[i:i+26] for i in range(0, len(values), 26)]
    if parts[0][1] <= 0. or any(face[0] <= 0. for face in parts):
        raise ValueError(('invalid mass or area', key))
    if parts[0] != [reduce(add, column) for column in zip(*parts[1:])]:
        raise ValueError(('face sum', key))
    return scale, parts


def properties(values):
    # Two scalars precede eight triples. The volume first moments occupy group four.
    start = 2 + 4*3
    return [*values[:2], *(x/values[1] for x in values[start:start+3])]


def check_center(parts, row):
    fields = row.split()
    radius, height = float(fields[1]), float(fields[3])
    _, _, x, y, z = properties(parts[0])
    if not (x*x+y*y < radius*radius and 0. < z < height):
        raise ValueError(('centroid outside cylinder', x, y, z, radius, height))


def dimensions(key, row, scale):
    fields = row.split()
    ends = [float(t) > 0. for t in fields[9::4]]
    if fields[0] != '6' or len(set(ends)) != int(fields[6]):
        raise ValueError(('rim input', key))
    low, high = (fields[4] if flag in ends else '0' for flag in (False, True))
    return f'{key} {fields[1]} {fields[3]} {low} {high} {scale}\n'


def compare(parts, reference):
    actual, target = properties(parts[0]), properties(reference[0])
    delta = operations.error(actual, target)
    return dict(exact_properties=int(bits(actual) == bits(target)),
                exact_body=int(bits(parts[0]) == bits(reference[0])),
                outside=int(delta > 1.e-7), max_error=delta,
                max_area=abs(actual[0]/target[0]-1.), max_volume=abs(actual[1]/target[1]-1.),
                max_centroid=dist(actual[2:], target[2:]),
                max_moment=max(abs(a-b) for x, y in zip(parts, reference)
                               for a, b in zip(x[2:], y[2:])),
                max_face_area=max(abs(x[0]/y[0]-1.) for x, y in zip(parts[1:], reference[1:])),
                max_face_volume=max(operations.error([x[1]], [y[1]])
                                    for x, y in zip(parts[1:], reference[1:])),
                face_fields_outside=sum(operations.error([a], [b]) > 1.e-7
                                        for x, y in zip(parts[1:], reference[1:])
                                        for a, b in zip(x, y)))


def process(batch, args, replay):
    payload = ''.join(f'{key} {row}\n' for key, row in batch)
    output = rails.run(args.original, payload, '--integrals')[0].splitlines()
    if len(output) != len(batch):
        raise ValueError('missing reference solids')
    refs = [decode(line, key, 3+int(row.split()[6])) for line, (key, row) in zip(output, batch)]
    inputs = [''.join(dimensions(i, row, ref[0] if supplied else '0')
                      for (i, row), ref in zip(batch, refs)) for supplied in (False, True)]
    bodies, records = rails.observe(args.observer, batch)
    for line, (key, row), (_, parts) in zip(bodies.splitlines(), batch, refs, strict=True):
        fields = line.split()
        # The original Print path divides moments[4] by mass in C++, outside this parser.
        direct = list(map(float, fields[4:9]))
        if int(fields[0]) != key or bits(direct) != bits(properties(parts[0])):
            raise ValueError(('reference mass or centroid layout', key, direct))
        check_center(parts, row)
    contacts = iter(records[::2])
    expected = [(i, scale, face) for (i, _), (scale, parts) in zip(batch, refs)
                for face in parts[4:]]
    jets = ''.join(f'{i} {scale} {next(contacts)}' for i, scale, _ in expected)
    if next(contacts, None) is not None or len(records) != 2*len(expected):
        raise ValueError('unexpected contact records')

    def run(data, mode):
        local = rails.run(args.local, data, mode)[0]
        for binary in replay:
            if rails.run(binary, data, mode)[0] != local:
                raise ValueError(('inconsistent replay', binary, mode, batch[0][0]))
        return local.splitlines()

    lifted = run(jets, '--contact-integrals')
    if len(lifted) != len(expected):
        raise ValueError('missing ruled faces')
    exact = 0
    for line, (key, _, target) in zip(lifted, expected):
        index, *fields = line.split()
        row = list(map(float, fields))
        if int(index) != key or len(row) != 26 or not all(map(isfinite, row)):
            raise ValueError(('invalid ruled face', key))
        exact += bits(row) == bits(target)

    answers = {name: run(data, '--integrals') for name, data in zip(('stock', 'scaled'), inputs)}
    if any(len(lines) != len(batch) for lines in answers.values()):
        raise ValueError('missing independent bodies')
    result = []
    for j, ((key, _), (scale, ref)) in enumerate(zip(batch, refs)):
        same = (int(answers['scaled'][j].split()[0]) == key and
                float(answers['scaled'][j].split()[2]) == float(scale))
        if not same:
            raise ValueError(('changed reference scale', key))
        metrics = {}
        for name, lines in answers.items():
            _, parts = decode(lines[j], key, len(ref)-1)
            check_center(parts, batch[j][1])
            metrics[name] = compare(parts, ref)
        result.append((key, metrics))
    return result, len(expected), exact


def group(rows, args, replay):
    parts = [rows[i:i+16] for i in range(0, len(rows), 16)]
    result = dict(cases=len(rows), input_sha256=sha256(
        ''.join(f'{i} {row}\n' for i, row in rows).encode()).hexdigest(),
        replays=len(replay), bevels=0, exact_contact_integrals=0, stock={}, scaled={})
    with ThreadPoolExecutor(max_workers=args.jobs) as pool:
        for values, count, exact in pool.map(lambda batch: process(batch, args, replay), parts):
            result['bevels'] += count
            result['exact_contact_integrals'] += exact
            for key, metrics in values:
                for name, stats in metrics.items():
                    target = result[name]
                    for k, value in stats.items():
                        if k.startswith('max_'):
                            if k not in target or value > target[k]:
                                target[k] = value
                                target['case_'+k] = key
                        else:
                            target[k] = target.get(k, 0) + value
    result['faces'] = 3*len(rows)+result['bevels']
    return result


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('local', 'observer', 'original', 'output'):
        parser.add_argument(name, type=Path)
    parser.add_argument('--replay', type=Path, action='append', default=[])
    parser.add_argument('--checked', type=Path, help='extra mixed-set replay with sanitizers')
    parser.add_argument('--count', type=int, default=1024)
    parser.add_argument('--jobs', type=int, default=4)
    args = parser.parse_args()
    if args.count < 1 or args.jobs < 1:
        parser.error('positive count and jobs required')
    mixed = [(i, row) for i, (name, row, *_) in enumerate(operations.cases(1000), 1) if name == 'rim']
    extra = [(i, row) for i, (_, row, _) in enumerate(blends.cases(args.count, 'rim'), 1)]
    checked = [args.checked] if args.checked else []
    report = dict(seed=blends.SEED, mixed=group(mixed, args, args.replay+checked))
    print(report['mixed'], flush=True)
    report['extra'] = group(extra, args, args.replay)
    print(report['extra'], flush=True)
    args.output.write_text(json.dumps(report, indent=2, sort_keys=True)+'\n')
