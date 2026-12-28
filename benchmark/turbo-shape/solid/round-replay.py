"""Replay retained round results in independent processes with deterministic ordering."""

import argparse
from concurrent.futures import ThreadPoolExecutor
import hashlib
import json
from pathlib import Path
import runpy
import subprocess
import time

HERE = Path(__file__).resolve().parent
REFERENCE = HERE / 'results/release/round-replay.json'


def inputs():
    """Read the same case generators as the live reference comparisons."""
    cases = runpy.run_path(str(HERE / 'curvature-compare.py'))['cases']
    generate = runpy.run_path(str(HERE / 'variable-check.py'))['generate']
    corners = runpy.run_path(str(HERE / 'setback-compare.py'))['cases']
    return {
        'curvature': list(cases()),
        'variable': [(i, *row) for i, row in enumerate(generate())],
        'setback': list(corners()),
    }


def encode(rows):
    """Emit a newline-terminated record for each request."""
    return [' '.join(map(str, row)) + '\n' for row in rows]


def invoke(args, rows):
    """Run a fresh process and require complete output including refused edits."""
    data = subprocess.check_output(args, input=''.join(rows), text=True, timeout=240)
    records = data.splitlines(keepends=True)
    if rows and len(records) != len(rows):
        raise ValueError((args, len(records), len(rows)))
    return records


def digest(lines):
    """Hash the entire stream, including field order and round-trip decimal precision."""
    return hashlib.sha256(''.join(lines).encode()).hexdigest()


def replay(args):
    """Split independent edits into batches and assemble results in original input order."""
    work = inputs()
    if list(map(len, work.values())) != [448, 7812, 50]:
        raise ValueError('Case generator changed')
    if args.extended:
        work['traced'] = [row for row in work['variable'] if row[1] == 'B']
        work['corner'] = list(runpy.run_path(str(HERE / 'g2-corner-compare.py'))['cases']())
        work['lip'] = runpy.run_path(str(HERE / 'lip-check.py'))['inputs']()
        if [len(work[key]) for key in ('traced', 'corner', 'lip')] != [576, 60, 96]:
            raise ValueError('Extended case generator changed')
    if args.removing:
        removing = runpy.run_path(str(HERE / 'removing-check.py'))['cases']
        work['removing'] = [(i, *row) for i, row in enumerate(removing())]
        if len(work['removing']) != 434:
            raise ValueError('Removing case generator changed')
    sizes = {'setback': 2, 'corner': 2, 'traced': 24,
             'curvature': 64, 'variable': 64, 'lip': 12, 'removing': 32}
    flags = {'setback': [], 'lip': [], 'traced': ['--traced']}
    captured = {}
    start = time.monotonic()
    with ThreadPoolExecutor(max_workers=args.jobs) as pool:
        tasks = {}
        # Submit the longest edits first. Never interleave lines from different solids.
        for name in ('corner', 'setback', 'traced', 'curvature', 'variable', 'removing', 'lip'):
            if name not in work:
                continue
            cases = work[name]
            if name in ('corner', 'lip'):
                executable = args.extended[0 if name == 'corner' else 1]
            else:
                executable = args.variable if name == 'traced' else getattr(args, name)
            command = [executable, *flags.get(name, ['--compare'])]
            # The last rows of the variable stream build complete solids. Keep them separate
            # from the cheap law and section samples so one worker cannot inherit all edits.
            rows = encode(cases)
            size = sizes[name]
            cuts = [0, 7200] if name == 'variable' else [0]
            cuts.extend(range(cuts[-1]+size, len(rows), size))
            cuts.append(len(rows))
            tasks[name] = [pool.submit(invoke, command, rows[i:j])
                           for i, j in zip(cuts, cuts[1:])]
        for name, futures in tasks.items():
            result = [line for future in futures for line in future.result()]
            if name == 'setback':
                result = [line.split(' ', 1)[1] for line in result]
            captured[name] = {'rows': len(result), 'inputs': digest(encode(work[name])),
                              'outputs': digest(result)}
    elapsed = time.monotonic() - start
    print(f'rows={sum(map(len, work.values()))} jobs={args.jobs} elapsed_s={elapsed:.6f}')
    expected = json.loads(REFERENCE.read_text())
    if args.output:
        if args.output.resolve() == REFERENCE.resolve():
            raise ValueError('The candidate must be separate from the reference')
        args.output.write_text(json.dumps(captured, indent=2) + '\n')
    for name, data in captured.items():
        if data != expected[name]:
            raise ValueError((name, 'baseline mismatch', data, expected[name]))


def main():
    """Require the three local executables and an explicit batch concurrency."""
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ['curvature', 'variable', 'setback']:
        parser.add_argument(name, type=Path)
    parser.add_argument('--jobs', type=int, choices=range(1, 17), default=4)
    parser.add_argument('--extended', type=Path, nargs=2, metavar=('G2_CORNER', 'LIP'),
                        help='Include the 576 traced boxes, 60 corner fits and 96 raised lips')
    parser.add_argument('--removing', type=Path, help='Include the 434 overflow and deletion comparisons')
    parser.add_argument('--output', type=Path, help='Save a candidate digest for review')
    replay(parser.parse_args())


if __name__ == '__main__':
    main()
