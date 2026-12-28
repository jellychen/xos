"""Time identical ruled-face integral results on balanced native contact data."""

from hashlib import sha256
from pathlib import Path
from statistics import median
import argparse
import json
import struct

import operations
import rails


def execute(binary, payload, native):
    text, timing = rails.run(binary, payload, '--time-integrals')
    times = [int(t) for t in timing.splitlines()]
    curves = []
    for row in text.splitlines():
        key, *fields = row.split()
        if native:
            fields = fields[1:]
        if not fields or len(fields) % 26:
            raise ValueError(('incomplete face vector', key))
        for i in range(0, len(fields), 26):
            curves.append((int(key), struct.pack('26d', *map(float, fields[i:i+26]))))
    if len(times) != len(curves) or min(times) <= 0:
        raise ValueError('invalid timing samples')
    return sum(times), curves, text


def compare(args):
    rows = [(i, row) for i, (name, row, *_) in enumerate(operations.cases(1000), 1) if name == 'rim']
    source = ''.join(f'{i} {row}\n' for i, row in rows)
    _, target, output = execute(args.original, source, True)
    _, records = rails.observe(args.observer, rows)
    if len(records) != 2*len(target) or len(target) != 126:
        raise ValueError('unexpected trace count')
    scale = {int(line.split()[0]): line.split()[1] for line in output.splitlines()}
    data = ''.join(f'{key} {scale[key]} {record}' for (key, _), record in zip(target, records[::2]))
    if execute(args.local, data, False)[1] != target:
        raise ValueError('different warmup results')
    runs = dict(smlib=[], local=[])
    for i in range(args.rounds):
        for name in (('local', 'smlib') if i % 2 else ('smlib', 'local')):
            if name == 'local':
                elapsed, actual, _ = execute(args.local, data, False)
            else:
                elapsed, actual, _ = execute(args.original, source, True)
            if actual != target:
                raise ValueError(('timed integral drift', i, name))
            runs[name].append(elapsed)
    ns = {name: median(values)/len(target) for name, values in runs.items()}
    return dict(cases=len(rows), faces=len(target), fields=26*len(target),
                input_sha256=sha256(source.encode()).hexdigest(),
                output_sha256=sha256(b''.join(v for _, v in target)).hexdigest(),
                warmups=1, total_ns=runs, median_ns_per_face=ns,
                ratio=ns['smlib']/ns['local'])


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('local', 'observer', 'original', 'output'):
        parser.add_argument(name, type=Path)
    parser.add_argument('--rounds', type=int, default=5)
    args = parser.parse_args()
    if args.rounds < 1:
        parser.error('positive rounds required')
    result = compare(args)
    args.output.write_text(json.dumps(result, indent=2, sort_keys=True)+'\n')
    print(result)
