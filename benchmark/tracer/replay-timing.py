"""Compare paired Tracer and Cycles API calls using the original replay coverage manifest.

Usage: python replay-timing.py metrics.json trace-metal-native.log cycles-directory output.csv
Use trace-replay --trace-runs=3 and cycles-replay.py --runs 3 with the same sample budget.
"""

import argparse
import csv
import json
import math
import statistics
from pathlib import Path


def read_trials(path):
    """Keep traversal and shading separate, rejecting device switches or lost frames."""
    trials, completed, successful = {}, {}, set()
    for line in path.read_text().splitlines():
        parts = line.split()
        if not parts:
            continue
        if parts[0] == 'FAIL':
            raise ValueError(line)
        if parts[0] == 'OK':
            if parts[1] not in completed or parts[1] in successful:
                raise ValueError('Unexpected completion: ' + line)
            successful.add(parts[1])
        if parts[0] == 'TIME':
            _, name, run, ms, backend, gpu = parts
            # TraceBackend::CPU is one. All other concrete backends must integrate on device.
            if backend not in {'1', '2', '3', '4', '5', '6', '7', '8'} or gpu != ('0' if backend == '1' else '1'):
                raise ValueError('Backend and integrator mismatch: ' + line)
            times, device = trials.setdefault(name, ([], (backend, gpu)))
            if device != (backend, gpu) or int(run) != len(times):
                raise ValueError('Inconsistent timing record: ' + line)
            times.append(float(ms))
        if parts[0] == 'TRACE':
            _, name, backend, gpu, paths = parts
            if name in completed or trials[name][1] != (backend, gpu):
                raise ValueError('Unexpected trace result: ' + line)
            completed[name] = int(paths)
    if trials.keys() != completed.keys() or successful != completed.keys():
        raise ValueError('Missing trace result')
    return trials, completed


def pairs(manifest, log, cycles):
    """Take the median per scene before adding frame times across the batch."""
    trials, paths = read_trials(log)
    if sorted(item['id'] for item in manifest) != sorted(paths):
        raise ValueError('Scene inventory mismatch')
    for item in manifest:
        name = item['id']
        record = json.loads((cycles/(name+'.json')).read_text())
        for key in ('width', 'height', 'draws', 'triangles', 'skipped'):
            if record[key] != item[key]:
                raise ValueError(f'{name}: mismatched {key}')
        if record['width'] * record['height'] * record['spp'] != paths[name]:
            raise ValueError(f'{name}: different sampling budgets')
        times, (backend, gpu) = trials[name]
        tracer, reference = times[1:], record['render_ms']
        if not tracer or len(tracer) != len(reference) or len(record['warmup_ms']) != 1:
            raise ValueError(f'{name}: unmatched trials')
        if any(not math.isfinite(t) or t <= 0 for t in tracer + reference):
            raise ValueError(f'{name}: invalid duration')
        a, b = statistics.median(tracer), statistics.median(reference)
        yield dict(id=name, scope=item['scope'], spp=record['spp'], bounces=record['bounces'],
                   backend=backend, gpu_integration=int(gpu), cycles=record['device'],
                   tracer_ms=a, cycles_ms=b, speedup=b/a, at_least_3x=b >= 3*a,
                   tracer_trials_ms=tracer, cycles_trials_ms=reference)


def report(title, rows):
    """A total-time ratio gives a slow scene the same cost it has in the original batch."""
    if not rows:
        return
    a = sum(row['tracer_ms'] for row in rows)
    b = sum(row['cycles_ms'] for row in rows)
    passed = sum(row['at_least_3x'] for row in rows)
    print(f'{title}: {len(rows)} scenes, Tracer {a/1000:.3f}s, Cycles {b/1000:.3f}s, '
          f'{b/a:.3f}x, {passed} at least 3x, {sum(row["speedup"] < 1 for row in rows)} slower')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ('manifest', 'log', 'cycles', 'csv'):
        parser.add_argument(key, type=Path)
    args = parser.parse_args()
    rows = list(pairs(json.loads(args.manifest.read_text()), args.log, args.cycles))
    if not rows or len({(r['spp'], r['bounces'], r['backend'], r['cycles']) for r in rows}) != 1:
        raise ValueError('Expected a nonempty comparison with fixed settings')
    with args.csv.open('w', encoding='utf-8-sig', newline='') as stream:
        writer = csv.DictWriter(stream, fieldnames=list(rows[0]))
        writer.writeheader()
        writer.writerows(rows)
    report('All including insufficient coverage', rows)
    for label in ('主体', '局部', '不足'):
        report(label, [r for r in rows if r['scope'] == label])
    usable = [r for r in rows if r['scope'] in ('主体', '局部')]
    report('Subject and partial', usable)
    report('GPU integration', [r for r in usable if r['gpu_integration']])
    report('Host integration', [r for r in usable if not r['gpu_integration']])
