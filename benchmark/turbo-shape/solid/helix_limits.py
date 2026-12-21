"""Record contact, overlap and argument limits separately from the separated coil sample."""

import argparse
import json
from math import isfinite, pi
from pathlib import Path

from helices import measure


def cases():
    """Name, shared native inputs and analytic volume where the union is supported."""
    yield 'square', '2 2 .0001 0 0 1 4 5 0 5 1 6 1 6 0', 22*pi
    yield 'touching', '1 2 .0001 0 0 1 4 5 0 5 1 6 1 6 0', 22*pi
    yield 'overlap', '0.9 2 .0001 0 0 1 4 5 0 5 1 6 1 6 0', 20.9*pi
    yield 'clearance', '1.001 2 .0001 0 0 1 4 5 0 5 1 6 1 6 0', 22*pi
    yield 'on_axis', '2 2 .0001 0 0 1 4 0 0 0 1 1 1 1 0', 2*pi
    yield 'across_axis', '2 2 .0001 0 0 1 4 -1 0 -1 1 1 1 1 0', None
    yield 'shift_to_axis', '2 2 .0001 0 1 0 -5 1 4 5 0 5 1 6 1 6 0', None
    yield 'shift_from_axis', '2 2 .0001 0 1 0 1 1 4 0 0 0 1 1 1 1 0', 6*pi
    yield 'no_rise', '0 2 .0001 0 0 1 4 5 0 5 1 6 1 6 0', None
    yield 'minimum_short', '2 .001 .0001 0 0 1 4 5 0 5 1 6 1 6 0', .011*pi
    yield 'below_minimum', '2 .0009 .0001 0 0 1 4 5 0 5 1 6 1 6 0', None
    yield 'repeated_turn', '2 2 .0001 0 2 0 0 0 .2 1 4 5 0 5 1 6 1 6 0', None
    yield 'excess_turn', '2 2 .0001 0 2 0 0 3 .2 1 4 5 0 5 1 6 1 6 0', None
    yield 'below_tolerance', '2 2 .0000001 0 0 1 4 5 0 5 1 6 1 6 0', None
    yield 'round', '2 2 .0001 0 0 0 5.5 .5 .5', 5.5*pi*pi
    yield 'tangent_round', '1 2 .0001 0 0 0 5.5 .5 .5', None
    yield 'end_clamp', '-2 2 .0001 0 2 .25 -.5 1.75 .5 1 4 5 0 5 1 6 1 6 0', 22*pi
    yield 'crossed', '2 2 .0001 0 0 1 4 5 0 5 1 6 0 6 1', None
    yield 'collinear', '2 2 .0001 0 0 1 4 5 0 5 1 5 2 5 3', None
    yield 'triangle', '2 2 .0001 0 0 1 3 5 0 5 1 6 .5', 32*pi/3


def run(args):
    data = list(cases())
    text = ''.join(f'{i} {row}\n' for i, (_, row, _) in enumerate([data[0], *data]))
    programs = {'cpp': args.local, 'rust': args.reference}
    outputs = {key: measure(program, text)[0] for key, program in programs.items()}
    failures, records = [], {}
    unsupported = {'touching', 'overlap', 'on_axis'}
    for i, (name, row, expected) in enumerate(data):
        record = {'input': row, 'expected_volume': expected, 'cpp_missing': name in unsupported}
        for key in programs:
            result = outputs[key][i].split()
            if int(result[0]) != i+1:
                raise RuntimeError('out of order')
            refuse = expected is None or (key == 'cpp' and name in unsupported)
            if len(result) == 9:
                actual = list(map(float, result[4:]))
                record[key] = actual
                if refuse or not all(map(isfinite, actual)) or abs(actual[1]-expected) > 1e-8:
                    failures.append([name, key])
            else:
                record[key] = result[1]
                if not refuse or result[1] != 'refused':
                    failures.append([name, key])
        if expected is not None and name not in unsupported and all(
                isinstance(record[k], list) for k in programs):
            if max(abs(a-b) for a, b in zip(record['cpp'], record['rust'])) > 1e-8:
                failures.append([name, 'pair'])
        records[name] = record
    return dict(cases=records, missing=sorted(unsupported), failures=failures)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('reference')
    parser.add_argument('local')
    parser.add_argument('output', type=Path)
    args = parser.parse_args()
    report = run(args)
    args.output.write_text(json.dumps(report, allow_nan=False, indent=2)+'\n')
    if report['failures']:
        raise RuntimeError(report['failures'])
    print(len(report['cases']), 'checks, known gaps', report['missing'])
