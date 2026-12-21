"""Alternate two Release builds of ts-solid-query-scale and check every measurement."""

import argparse
import csv
import json
from pathlib import Path
from statistics import median
import subprocess


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('linear', type=Path)
    parser.add_argument('indexed', type=Path)
    parser.add_argument('report', type=Path)
    args = parser.parse_args()
    expected = {(str(n), group) for n in (66, 258, 1026, 4098) for group in ('cap', 'wall')}
    results = {}
    for i in range(4):
        order = [('linear', args.linear), ('indexed', args.indexed)]
        for label, path in order if i % 2 == 0 else order[::-1]:
            data = subprocess.check_output([path, '--pick'], text=True)
            rows = list(csv.DictReader(data.splitlines()))
            if len(rows) != len(expected) or {(r['faces'], r['group']) for r in rows} != expected:
                raise ValueError('Missing or duplicate shape')
            for row in rows:
                error = float(row['max_error'])
                elapsed = float(row['median_ns'])
                if row['rays'] != '10000' or not (0 <= error < 1.e-8 and 0 < elapsed < 1.e12):
                    raise ValueError(row)
                key = row['faces']+'/'+row['group']
                group = results.setdefault(key, dict(linear=[], indexed=[], max_error=0.))
                group['max_error'] = max(group['max_error'], error)
                group[label].append(elapsed)
    for key, group in results.items():
        x, y = median(group['linear']), median(group['indexed'])
        print(key, round(x, 2), round(y, 2), round(x/y, 2))
    args.report.write_text(json.dumps(results, indent=2, allow_nan=False)+'\n')


if __name__ == '__main__':
    main()
