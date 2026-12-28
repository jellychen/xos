"""Independently locate the ancillary changes after SOLID-009 by polygonal convergence."""
import csv
import math
from pathlib import Path
import runpy

HERE = Path(__file__).resolve().parent
spline = runpy.run_path(str(HERE / 'arc-recovery.py'))['spline']


def locate(row, steps):
    """Accumulate distances in traversal order and interpolate the target chord."""
    point, knots, (lo, hi, _, start, distance, _, _) = spline(row['input'])
    parameter = 'parameter' in row['fields']
    reverse = parameter and distance < 0
    if parameter:
        lo, hi = (knots[0], start) if reverse else (start, knots[-1])
    stops = sorted({lo, hi, *(t for t in knots if lo < t < hi)}, reverse=reverse)
    ts = [stops[0]]
    lengths = [0.]
    previous = point(ts[0])
    for a, b in zip(stops, stops[1:]):
        for i in range(1, steps+1):
            t = b if i == steps else a+(b-a)*i/steps
            p = point(t)
            lengths.append(lengths[-1]+math.dist(previous, p))
            ts.append(t)
            previous = p
    target = abs(distance) if parameter else lengths[-1]/2
    j = next(i for i, value in enumerate(lengths) if value >= target)
    f = (target-lengths[j-1])/(lengths[j]-lengths[j-1])
    t = ts[j-1]+f*(ts[j]-ts[j-1])
    return [t] if parameter else point(t)


def check(row):
    """Compare direction-specific parameter errors or spatial midpoint errors."""
    coarse, fine = (locate(row, n) for n in (2048, 8192))
    span = slice(3,4) if len(fine) == 1 else slice(13,16)
    errors = [math.dist(fine, list(map(float, row[k].split()[span]))) for k in ('local', 'native')]
    return [row['seed'], row['id'], row['fields'], math.dist(coarse, fine), *errors]


if __name__ == '__main__':
    with (HERE / 'arc-recovery.csv').open() as source:
        rows = [r for r in csv.DictReader(source) if 'length' not in r['fields'] or 'parameter' in r['fields']]
    with (HERE / 'arc-location.csv').open('w') as output:
        writer = csv.writer(output, lineterminator='\n')
        writer.writerow('seed id fields refinement_delta local_error native_error'.split())
        writer.writerows(map(check, rows))
