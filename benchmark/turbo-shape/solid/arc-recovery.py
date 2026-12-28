"""Keep exact discrepancies and test each changed length against independent de Boor chords."""

import argparse
import bisect
import csv
import math
import runpy
import subprocess
import tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

BASE = runpy.run_path(str(Path(__file__).with_name("smlib-lengths.py")))


def spline(line):
    """Read a clamped spline and build an independent homogeneous de Boor evaluator."""
    degree, size, *data = line.split()
    d, n = int(degree), int(size)
    data = list(map(float, data))
    knots = data[:n+d+1]
    poles = [data[n+d+1+4*i:n+d+5+4*i] for i in range(n)]

    def point(t):
        j = min(n-1, bisect.bisect_right(knots, t)-1)
        row = poles[j-d:j+1]
        for level in range(1, d+1):
            for i in range(d, level-1, -1):
                k = j-d+i
                a = (t-knots[k])/(knots[k+d-level+1]-knots[k])
                row[i] = [(1-a)*x+a*y for x, y in zip(row[i-1], row[i])]
        return [x/row[d][3] for x in row[d][:3]]

    return point, knots, data[-7:]


def bound(line, reference):
    """Refine an independent polygonal lower bound until it exceeds the original length."""
    point, knots, (lo, hi, eps, *_) = spline(line)
    stops = sorted({lo, hi, *(t for t in knots if lo < t < hi)})
    for count in (16, 64, 256, 1024, 4096):
        previous = point(lo)
        chords = []
        for a, b in zip(stops, stops[1:]):
            for i in range(1, count+1):
                p = point(b if i == count else a+(b-a)*i/count)
                chords.append(math.dist(previous, p))
                previous = p
        total = math.fsum(chords)
        if total > reference:
            break
    return total, eps


def batch(args, folder, seed):
    """Compare all five operations, retaining any affected row and its original inputs."""
    source = folder / seed
    if seed == 'edges':
        BASE['difficult'](source)
    else:
        BASE['generate'](source, 10000, int(seed))
    paths = [source.with_suffix(ext) for ext in ('.local', '.reference')]
    for exe, path in zip((args.local, args.reference), paths):
        subprocess.run([exe, source, path], check=True, stdout=subprocess.DEVNULL)
    row = BASE['ROW']
    results = []
    with source.open() as lines, paths[0].open('rb') as local, paths[1].open('rb') as native:
        for i, line in enumerate(lines):
            a, b = local.read(row.size), native.read(row.size)
            new, old = row.unpack(a), row.unpack(b)
            if a == b:
                continue
            fields = [name for name, (l, h) in BASE['FIELDS'].items() if a[8*l:8*h] != b[8*l:8*h]]
            chord, eps = bound(line, old[1]) if 'length' in fields else ('', '')
            results.append((seed, i, ' '.join(fields), new[0], new[1], old[0], old[1], chord, eps,
                            ' '.join(map(str,new)), ' '.join(map(str,old)), line.strip()))
        if local.read(1) or native.read(1):
            raise ValueError("extra rows")
    return results


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ('local', 'reference', 'output'):
        parser.add_argument(key, type=Path)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as tmp, ThreadPoolExecutor(3) as pool:
        jobs = [pool.submit(batch, args, Path(tmp), key) for key in ('76121', '89761', 'edges')]
        rows = [r for job in jobs for r in job.result()]
    with args.output.open('w') as stream:
        writer = csv.writer(stream, lineterminator='\n')
        writer.writerow('seed id fields ok length native_ok native_length chord accuracy local native input'.split())
        writer.writerows(rows)
    changes = [r for r in rows if 'length' in r[2]]
    unsupported = [r[:9] for r in changes if not (r[3] and r[5] and r[6] < r[7] <= r[4])]
    print(len(rows), len(changes), len(unsupported), unsupported[:3])
    if unsupported:
        raise SystemExit(1)


if __name__ == '__main__':
    main()
