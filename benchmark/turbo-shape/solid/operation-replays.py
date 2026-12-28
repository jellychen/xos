"""Compare repeated original SMLib runs on the same ordered box reductions."""

import argparse
from collections import Counter
import json
from pathlib import Path

from operations import audit, cases, compare, digest, run


def probe(local, smlib):
    rows = {i: r for i, r in enumerate(cases(1000), 1) if r[1].startswith('10 ')}
    native = run(local, rows)
    baseline = run(smlib, rows)
    baseline_hash = digest(native)
    changes = set()
    series = []
    maximum = 0.
    witness = None
    for trial in range(5):
        if trial and digest(run(local, rows)) != baseline_hash:
            raise RuntimeError('unstable local output')
        current = run(smlib, rows) if trial else baseline
        groups, _ = audit(rows, native, current)
        differences = Counter()
        for i in rows:
            status, delta = compare(current[i], baseline[i])
            if status == 'bits':
                continue
            if status != 'within':
                raise ValueError((i, status, delta))
            if delta > maximum:
                maximum = delta
                witness = dict(id=i, data=rows[i][1], original=baseline[i], replay=current[i])
            changes.add(i)
            differences[rows[i][0]] += 1
        series.append(dict(sha256=digest(current), changes_from_first=differences,
                           matching_native_bits=sum(v['bits'] for v in groups.values())))
    return dict(rows=len(rows), native_sha256=baseline_hash, runs=series, changed=len(changes),
                max_scaled_difference=maximum, example=witness)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ('local', 'smlib', 'output'):
        parser.add_argument(key, type=Path)
    args = parser.parse_args()
    report = probe(args.local, args.smlib)
    args.output.write_text(json.dumps(report, indent=2, sort_keys=True)+'\n')
    print(report['changed'], report['max_scaled_difference'])
    print([item['matching_native_bits'] for item in report['runs']])
