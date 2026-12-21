"""Verify disconnected sheet trims, solid partitions and face imprints on perforated combs."""

import argparse
import json
from pathlib import Path
import random
import subprocess


def fixture(rng, index):
    teeth = 2 + index // 2 % 11
    step = rng.uniform(2, 5)
    width = rng.uniform(.35, .85)*step
    length = (teeth-1)*step+width
    level = rng.uniform(3, 4)
    heights = [rng.uniform(5, 10) for _ in range(teeth)]
    radius = .2*width
    side = 1 if index % 2 else -1
    rim = [(0., 0.), (length, 0.)]
    holes = []
    picks = []
    targets = []
    # The base supports every prong. Sum signed rectangular areas and first moments.
    area = length*2
    mx, my = area*length/2, area
    for i in reversed(range(teeth)):
        left, right = i*step, i*step+width
        center = (left+right)/2
        if i < teeth-1:
            rim.append((right, 2.))
        rim.extend(((right, heights[i]), (left, heights[i])))
        if i:
            rim.append((left, 2.))
        if (i+index//4) % 3:
            holes.append([(center-radius, .5), (center-radius, 1.5),
                          (center+radius, 1.5), (center+radius, .5)])
            area -= 2*radius
            mx -= 2*radius*center
            my -= 2*radius
        base = width*(level-2)
        area += base
        mx += base*center
        my += base*(level+2)/2
        if side > 0:
            picks.append((center, (heights[i]+level)/2))
            targets.append((width*(heights[i]-level), *picks[-1]))
    corners = 4*teeth
    if side < 0:
        picks = [(.5*width, .25)]
        targets = [(area, mx/area, my/area)]
        corners += 4*len(holes)
    fields = [index, level, side, len(picks)]
    fields.extend(x for point in picks for x in point)
    fields.append(1+len(holes))
    for points in [rim, *holes]:
        fields.append(len(points))
        fields.extend(x for point in points for x in point)
    return ' '.join(map(str, fields))+'\n', sorted(targets, key=lambda p: p[1]), corners


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('reference')
    parser.add_argument('local')
    parser.add_argument('output', type=Path)
    parser.add_argument('--count', type=int, default=512)
    args = parser.parse_args()
    rng = random.Random(85017)
    binaries = {'cpp': args.local}
    if args.reference != '-':
        binaries['rust'] = args.reference
    peak = {key: [0., 0.] for key in binaries}
    kept = 0
    for begin in range(0, args.count, 64):
        rows = [fixture(rng, j) for j in range(begin, min(args.count, begin+64))]
        stream = ''.join(row[0] for row in rows)
        kept += sum(len(row[1]) for row in rows)
        for key, binary in binaries.items():
            run = subprocess.run([binary, '--trim-trial'], input=stream, text=True,
                                 stdout=subprocess.PIPE, timeout=120)
            lines = run.stdout.splitlines()
            assert run.returncode == 0 and len(lines) == len(rows), (key, begin+len(lines))
            for i, (line, (_, expected, corners)) in enumerate(zip(lines, rows)):
                fields = line.split()
                n = len(expected)
                assert len(fields) == 5+3*n, (key, begin+i, line, n)
                assert list(map(int, fields[:5])) == [begin+i, n, n, corners, corners], (key, line)
                values = [list(map(float, fields[j:j+3])) for j in range(5, len(fields), 3)]
                for actual, target in zip(sorted(values, key=lambda p: p[1]), expected):
                    errors = [abs(actual[0]/target[0]-1),
                              max(abs(a-b) for a, b in zip(actual[1:], target[1:]))]
                    assert all(e < 1e-8 for e in errors), (key, begin+i, actual, target)
                    peak[key] = list(map(max, peak[key], errors))
    report = {'seed': 85017, 'passed': args.count, 'retained_regions': kept,
              'metrics': ['relative_area', 'absolute_centroid'], 'maximum_error': peak}
    payload = json.dumps(report, indent=2, allow_nan=False)
    print(payload)
    args.output.write_text(payload+'\n')


if __name__ == '__main__':
    main()
