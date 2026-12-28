"""Time the verified box corpus, alternating which library runs first."""

import argparse
import hashlib
import json
from pathlib import Path
from statistics import median
import subprocess

from placements import balls, records


def run(native, original, output):
    names = ('move', 'scale', 'mirror', 'shear', 'mixed')
    data = balls.encode(row for label, row in records() if label != 'svd')
    report = dict(boxes_per_group=2048, unit='ns', sha256=hashlib.sha256(data).hexdigest())
    groups = {name: dict(native=[], smlib=[]) for name in names}
    order = [('native', native), ('smlib', original)]
    for trial in range(6):
        for kind, exe in order:
            rows = subprocess.check_output([exe], input=data, timeout=120).splitlines()
            for name, row in zip(names, rows, strict=True):
                total, signature = map(int, row.split())
                group = groups[name]
                if signature != group.setdefault('signature', signature):
                    raise ValueError(('changed box coordinates', name, trial))
                if trial:
                    group[kind].append(total / 2048.)
        order.reverse()
    for group in groups.values():
        for key in ('native', 'smlib'):
            group[key + '_median'] = median(group[key])
        group['smlib_over_native'] = group['smlib_median'] / group['native_median']
    report['groups'] = groups
    output.write_text(json.dumps(report, indent=2, sort_keys=True) + '\n')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('native', type=Path)
    parser.add_argument('original', type=Path)
    parser.add_argument('output', type=Path)
    run(**vars(parser.parse_args()))
