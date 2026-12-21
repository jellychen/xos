"""Check batched body selections against the pinned kernel and known interior probes."""

import argparse
from collections import Counter, defaultdict
from math import dist, isclose, isfinite
from pathlib import Path
import json
import subprocess

from wall import SEED, fixture


HEADER = ['class', 'named_face', 'hits', 'first_depth', 'level', 'tolerance',
          'closest_distance', 'plane', *['first_point']*3, *['normal']*3,
          *['line']*3, *['closest_point']*3]
SAMPLE = ['classes', 'distances', 'on_face', 'outline', 'negative', 'positive']


def execute(program, batch):
    rows = ''.join(case[1] for case in batch)
    output = subprocess.check_output([program, '--selection-trial'], input=rows, text=True)
    for line, case in zip(output.splitlines(), batch, strict=True):
        index, *fields = line.split()
        assert index == case[1].split()[0]
        values = list(map(float, fields))
        assert all(map(isfinite, values))
        assert len(values) == len(HEADER) + (4+len(case[3][4]))*len(SAMPLE)
        yield values


def analytic(name, data):
    """Start outside, land on the named face, then step through and back by 0.001."""
    errors = []
    if data[:2] != [2, 1] or data[2] < 2 or data[3] <= 0:
        errors.append('named_entry')
    if abs(dist(data[11:14], [0, 0, 0])-1.) > 1.e-8:
        errors.append('unit_normal')
    if dist(data[8:11], data[14:17]) > 1.e-8:
        errors.append('line_return')
    if name != 'round_side':
        if (not isclose(data[3], 2., abs_tol=1.e-8) or
                not isclose(data[4], 2., abs_tol=1.e-8) or
                not isclose(data[5], 1.e-5, abs_tol=1.e-12) or data[7] != 1 or
                not isclose(data[6], 2., abs_tol=1.e-8) or
                dist(data[8:11], data[17:20]) > 1.e-8):
            errors.append('plane_measure')
    elif data[4:6] != [-1., -1.] or data[7] != 0:
        errors.append('curved_support')
    samples = data[len(HEADER):]
    if samples[:24:6] != [0, 2, 1, 0]:
        errors.append('regions')
    if samples[2:6] != [0, 0, 0, 0] or samples[8:12] != [1, 1, 0, 1]:
        errors.append('entry_sides')
    if samples[14:18] != [0, 0, 1, 1] or samples[20:24] != [0, 0, 0, 0]:
        errors.append('interior_sides')
    if any(samples[j] and not samples[j+1] for j in range(2, len(samples), 6)):
        errors.append('outline_subset')
    return errors


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('reference')
    parser.add_argument('candidate')
    parser.add_argument('report', type=Path)
    parser.add_argument('--count', type=int, default=1600)
    args = parser.parse_args()
    differences, examples = defaultdict(Counter), {}
    fields = samples = 0
    for start in range(0, args.count, 128):
        batch = list(map(fixture, range(start, min(start+128, args.count))))
        rust = execute(args.reference, batch)
        solid = execute(args.candidate, batch)
        for case, a, b in zip(batch, rust, solid, strict=True):
            name, line = case[:2]
            keys = HEADER + SAMPLE*(len(case[3][4])+4)
            fields += len(keys)
            samples += len(case[3][4])+4
            errors = {'pair/'+key for key, x, y in zip(keys, a, b, strict=True)
                      if not isclose(x, y, abs_tol=1.e-8, rel_tol=1.e-8)}
            for label, row in [('rust', a), ('solid', b)]:
                errors.update(label+'/'+key for key in analytic(name, row))
            for key in sorted(errors):
                differences[key][name] += 1
                examples.setdefault(key+'/'+name, dict(input=line.strip(), rust=a, solid=b))
    report = dict(seed=SEED, count=args.count, samples=samples, fields=fields,
                  differences=differences, examples=examples)
    args.report.write_text(json.dumps(report, indent=2, allow_nan=False)+'\n')
    print(args.count, samples, fields, dict(differences))
    if differences:
        raise SystemExit(1)


if __name__ == '__main__':
    main()
