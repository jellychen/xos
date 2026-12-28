"""Compare the two chamfer supports against the same radial section at native UV samples."""

from collections import Counter
from math import dist, hypot, isfinite
from struct import pack
from pathlib import Path
import argparse
import json

import operations


def measure(rows, output, reference=False):
    nets = Counter()
    size = 129 * 9
    faces = outliers = 0
    worst = (0., 0)
    for index, (_, data, *_) in rows.items():
        args = data.split()
        radius, _, height, distance = map(float, args[1:5])
        expected = sorted(float(z) > height / 2 for z in args[9::4])
        values = list(map(float, output[index]))
        header = 5 if reference else 0
        stride = 3 * size + header
        if len(values) != stride * len(expected) or not all(map(isfinite, values)):
            raise ValueError(('invalid profile grid', index))
        ends = []
        for offset in range(0, len(values), stride):
            if reference:
                nets[tuple(map(int, values[offset:offset+header]))] += 1
            points = values[offset+header:offset+stride]
            zs = points[2::3]
            top = min(zs) > height / 2
            ends.append(top)
            depths = [height-z if top else z for z in zs]
            if abs(min(depths)) > 1.e-8 or abs(max(depths)-distance) > 1.e-8:
                raise ValueError(('incomplete profile', index))
            peak = max(abs(hypot(x, y) - (radius-distance+depth))
                       for x, y, depth in zip(points[::3], points[1::3], depths))
            faces += 1
            outliers += peak > 1.e-7
            worst = max(worst, (peak, index))
        if sorted(ends) != expected:
            raise ValueError(('wrong end selected', index))
    stats = dict(faces=faces, points=faces*size, outside_1e_7=outliers,
                 max_radial_error=worst[0], worst_case=worst[1])
    if reference:
        stats['surfaces'] = [dict(degree=[u, v], controls=[m, n], rational=bool(r), faces=count)
                             for (u, v, m, n, r), count in sorted(nets.items())]
    return stats


def paired(rows, local, external):
    """Match walls by the selected cylinder end, keeping the native UV traversal."""
    def walls(values, header):
        stride = header + 3 * 129 * 9
        for start in range(0, len(values), stride):
            grid = list(map(float, values[start+header:start+stride]))
            yield min(grid[2::3]), grid

    worst = (0., 0)
    bits = outside = points = 0
    for index in rows:
        lhs = sorted(walls(local[index], 0))
        rhs = sorted(walls(external[index], 5))
        for (_, a), (_, b) in zip(lhs, rhs, strict=True):
            for j in range(0, len(a), 3):
                p, q = a[j:j+3], b[j:j+3]
                delta = dist(p, q)
                worst = max(worst, (delta, index))
                outside += delta > 1.e-7
                bits += pack('3d', *p) == pack('3d', *q)
                points += 1
    return dict(points=points, bits=bits, outside_1e_7=outside,
                max_distance=worst[0], worst_case=worst[1])


def compare(args):
    rows = {i: row for i, row in enumerate(operations.cases(1000), 1) if row[0] == 'rim'}
    local = operations.run(args.local, rows, '--profiles')
    for binary in args.replay:
        if operations.run(binary, rows, '--profiles') != local:
            raise ValueError(('different local replay', binary))
    external = operations.run(args.smlib, rows, '--profiles')
    result = dict(cases=len(rows), grid=[129, 9], replays=len(args.replay),
                  input_sha256=operations.digest({i: [r[1]] for i, r in rows.items()}),
                  local=measure(rows, local), smlib=measure(rows, external, reference=True))
    if result['local']['faces'] != result['smlib']['faces']:
        raise ValueError(('different chamfer counts', result))
    result['paired'] = paired(rows, local, external)
    if result['paired']['outside_1e_7']:
        raise ValueError(('different native grid geometry', result['paired']))
    return result


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('local', 'smlib', 'output'):
        parser.add_argument(name, type=Path)
    parser.add_argument('--replay', type=Path, action='append', default=[])
    options = parser.parse_args()
    report = compare(options)
    options.output.write_text(json.dumps(report, indent=2, sort_keys=True)+'\n')
    print(report)
