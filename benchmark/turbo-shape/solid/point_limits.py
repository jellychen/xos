"""Probe invalid point paths and retain raw outputs even for upstream-only successes."""

import argparse
import json
from pathlib import Path
import subprocess

from helices import errors


def fixtures():
    """Dimensions are chosen around the one-unit half-width of a square profile."""
    a, b, c = (0, 0, 0), (0, 0, 10), (10, 0, 10)
    path = [a, b, c, (10, 0, -5), (0, 0, -5), a]

    def row(points, kind=0, scale=1, twist=0):
        return ' '.join(map(str, (kind, len(points), 1, 1, scale, twist,
                                  *(x for point in points for x in point))))

    yield 'duplicate', row([a, b, b]), None
    yield 'reverse', row([a, b, a]), None
    yield 'crossing', row([a, b, c, (10, 0, 5), (-10, 0, 5)]), None
    for width in (2, 1.999, 2.001, 1):
        ideal = 4*(20+width) if width > 2 else None
        yield f'uturn_{width}', row([a, b, (width, 0, 10), (width, 0, 0)]), ideal
    yield 'backtrack', row([a, b, (.001, 0, 3)]), None
    yield 'loop', row(path), 200.
    yield 'closed_cavity', row(path, 1), 150.
    for factor in (0, .009, 101):
        yield f'scale_{factor}', row([a, b], 3, factor), None
    yield 'twist', row([a, b], 4, 1, 26), None
    yield 'coincident_guides', row([a, b], 7, 0), None
    yield 'crossed_guide', row([a, b], 6, -1), None
    for length in (1, 1.001, .999):
        ideal = 4*(10+length) if length > 1 else None
        yield f'short_leg_{length}', row([a, b, (length, 0, 10)]), ideal
    yield 'corner_seam', row([a, b, c, (10, 0, 0), a]), None


def measure(program, text):
    output = subprocess.run([program, '--point-trial'], input=text, text=True,
                            capture_output=True, check=True, timeout=120)
    rows = output.stdout.splitlines()
    if len(rows) != text.count('\n'):
        raise RuntimeError('missing row')
    for i, line in enumerate(rows, 1):
        fields = line.split()
        if int(fields[0]) != i:
            raise RuntimeError('input order')
        if fields[1:] == ['refused']:
            yield None
        elif len(fields) == 9:
            yield list(map(float, fields[4:]))
        else:
            raise RuntimeError(line)


def run(args):
    data = list(fixtures())
    text = ''.join(f'{i} {row}\n' for i, (_, row, _) in enumerate(data, 1))
    failures, missing, extra, records = [], [], [], {}
    for (name, row, volume), cpp, rust in zip(
            data, measure(args.local, text), measure(args.reference, text)):
        records[name] = dict(input=row, volume=volume, cpp=cpp, rust=rust)
        if volume is None:
            if cpp is not None:
                failures.append([name, 'unexpected solid'])
            if rust is not None:
                extra.append(name)
            continue
        if rust is None or abs(rust[1]-volume) > 1e-9:
            failures.append([name, 'reference volume'])
        if cpp is None:
            missing.append(name)
            if name != 'closed_cavity':
                failures.append([name, 'missing'])
        elif abs(cpp[1]-volume) > 1e-9 or (rust and max(errors(cpp, rust)) > 1e-8):
            failures.append([name, 'measurements'])
    report = dict(cases=records, unsupported=missing, reference_only_on_unsafe_inputs=extra,
                  failures=failures)
    args.output.write_text(json.dumps(report, allow_nan=False, indent=2)+'\n')
    print(len(records), 'cases, unsupported', missing, 'reference-only returns', extra)
    if failures:
        raise RuntimeError(failures)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('reference')
    parser.add_argument('local')
    parser.add_argument('output', type=Path)
    run(parser.parse_args())
