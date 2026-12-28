"""Build and replay the pinned Rust job controls against a pair of C++ configurations."""

import argparse
import hashlib
import json
import os
from pathlib import Path
import random
import subprocess
import tempfile


HERE = Path(__file__).resolve().parent
COMMIT = '2e34587e1c246dbce92b509ae07a7022344798c8'
MODULES = {
    'cancel': 'solidcore/crates/solidcore-ops/src/cancel.rs',
    'watch': 'crates/kernel-api/src/watch.rs',
    'stop': 'crates/smlib/src/stop.rs',
}


def build(root, output):
    """Link the actual kernel library and load the three upstream modules without edits."""
    root = root.resolve()
    target = Path(os.environ.get('CARGO_TARGET_DIR', root / 'solidcore/target')).resolve()
    head = subprocess.check_output(['git', 'rev-parse', 'HEAD'], cwd=root, text=True).strip()
    if head != COMMIT:
        raise ValueError('expected SolidCraft ' + COMMIT)
    subprocess.run(['git', 'diff', '--exit-code', 'HEAD', '--', 'solidcore/crates/solidcore-kernel'],
                   cwd=root, check=True)
    subprocess.run(['cargo', 'build', '--release', '--offline', '--locked', '--lib', '-p',
                    'solidcore-kernel', '--target-dir', target], cwd=root / 'solidcore', check=True)
    with tempfile.TemporaryDirectory() as tmp:
        folder = Path(tmp)
        wrapper = folder / 'replay.rs'
        src = ['extern crate self as solidcore_ops;']
        for name, path in MODULES.items():
            raw = subprocess.check_output(['git', 'show', COMMIT + ':' + path], cwd=root)
            (folder / (name + '.rs')).write_bytes(raw)
            src.append('pub mod ' + name + ';')
        src.append('include!(' + json.dumps(str(HERE / 'runtime-reference.rs')) + ');')
        wrapper.write_text('\n'.join(src) + '\n')
        lib = target / 'release'
        subprocess.run(['rustc', '--edition=2021', '-O', wrapper, '-L', 'dependency=' + str(lib / 'deps'),
                        '--extern', 'solidcore=' + str(lib / 'libsolidcore_kernel.rlib'),
                        '-o', output], check=True)


def fixtures(count):
    """Mix small budgets, exact boundaries, maximal counters and nested jobs."""
    rng = random.Random(274061)
    limits = (0, 1, 2, 5, 11, 12, 13, 24, 2**64 - 2, 2**64 - 1)
    for i in range(count):
        first, fuel = limits[i % len(limits)], limits[i // len(limits) % len(limits)]
        actions = rng.getrandbits(50)
        if i < 400:
            actions = i // 100
        yield f'{first} {fuel} {actions}\n'.encode()


def replay(args):
    """Verify every state transition before hashing either process's stdout."""
    programs = dict(reference=args.reference, serial=args.serial, tbb=args.tbb)
    hashes = {name: hashlib.sha256() for name in ('input', *programs)}
    rows = iter(fixtures(args.count))
    for start in range(0, args.count, 4096):
        batch = [next(rows) for _ in range(min(4096, args.count - start))]
        payload = b''.join(batch)
        hashes['input'].update(payload)
        reference = None
        for name, program in programs.items():
            raw = subprocess.check_output([program], input=payload, timeout=60)
            hashes[name].update(raw)
            if reference is None:
                reference = raw
                if raw.count(b'\n') != len(batch) or any(row.count(b' ') != 92 for row in raw.splitlines()):
                    raise ValueError('incomplete Rust trace')
            elif reference != raw:
                for i, (expected, actual) in enumerate(zip(reference.splitlines(), raw.splitlines(), strict=True)):
                    if expected != actual:
                        raise ValueError((name, start + i, batch[i], expected, actual))
                raise ValueError('changed line terminator')
    report = dict(solidcraft=COMMIT, count=args.count, polls_per_case=12, fields_per_case=93,
                  **{name: value.hexdigest() for name, value in hashes.items()})
    if args.count == 100000 and (
            report['input'] != '95565b85cb6d2d2dbdd012519d86954d6f94726e83090ee112041f9b799155f7' or
            report['reference'] != '53cba78b8fe8e184d6d822fe4726a368e2e8b8ec7c6352b7c51aa3d8437995f3'):
        raise ValueError('changed pinned runtime input or reference output')
    args.output.write_text(json.dumps(report, sort_keys=True, indent=2) + '\n')
    print(args.count, 'runtime traces match', report['reference'])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('reference', type=Path)
    parser.add_argument('--build', type=Path, help='pinned SolidCraft checkout')
    parser.add_argument('--serial', type=Path)
    parser.add_argument('--tbb', type=Path)
    parser.add_argument('--output', type=Path)
    parser.add_argument('--count', type=int, default=100000)
    args = parser.parse_args()
    if args.build:
        build(args.build, args.reference)
        if not (args.serial or args.tbb or args.output):
            return
    if not (args.serial and args.tbb and args.output) or args.count < 400:
        parser.error('supply both native binaries, output and at least 400 cases')
    replay(args)


if __name__ == '__main__':
    main()
