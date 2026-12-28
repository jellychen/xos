"""Stress both mesh conversions and check independent geometric invariants."""

import argparse
import collections
import concurrent.futures
import hashlib
import itertools
import math
from pathlib import Path
import runpy
import subprocess


suite = runpy.run_path(str(Path(__file__).with_name("mesh-fit-check.py")))
unsafe = {"intersection", "pinched", "shared-edge", "collinear", "bad-index"}
multipliers = {
    "box": 1., "reversed": 1., "tetra": 1. / 6., "tri-prism": .5,
    "frustum": 7. / 12., "separated": 2., "split-soup": 1.,
    "nested-positive": 1. - .6**3, "inward-cavity": 1. - .6**3,
    "nested-three-positive": 1. - .6**3 + .2**3, "oriented-island": 1. - .6**3 + .2**3,
    "tilted": 1., "translated": 1.,
}


def models(count):
    """Vary size, origin and cyclic axis order with deterministic, unique inputs."""
    index = 0
    for seed in itertools.count():
        for name, (points, faces) in suite["examples"](seed):
            if not points:
                continue
            if index == count:
                return
            scale = (64 + (index * 157) % 193) / 128
            axis = (seed + index) % 3
            shift = (index % 173 / 8., index // 173 % 167 / 4., -index // 28891)
            vertices = [tuple(value * scale + delta
                              for value, delta in zip(p[axis:] + p[:axis], shift))
                        for p in points]
            if name == "box":
                volume = points[1][0] * points[2][1] * points[4][2]
            expected = (volume * scale**3 * multipliers[name] if name in multipliers else None)
            yield index, name, vertices, faces, expected
            index += 1


def verify(binary, batch):
    """Bound subprocess and verification memory to one batch per worker."""
    rows = [(name, op, .001, p, t) for _, name, p, t, _ in batch for op in ("R", "C")]
    encoded = suite["encode"](rows)
    run = subprocess.run([binary, "--compare"], input=encoded, text=True,
                         capture_output=True, check=True)
    stats = collections.Counter()
    for i, (row, line) in enumerate(zip(rows, run.stdout.splitlines(), strict=True)):
        number, name, _, _, expected = batch[i // 2]
        op = row[1]
        state, data = suite["tokens"](line, i)
        stats[op, state] += 1
        if state == "invalid-record" or (name in unsafe and data) or (expected and not data):
            raise ValueError(f"unexpected {state} for {number} {name} {op}")
        if not data:
            continue
        if op == "R":
            if state != "repair" or (expected and data[12]):
                raise ValueError(f"invalid repair for {number} {name}")
            try:
                suite["inspect_repair"](data)
            except ValueError as error:
                raise ValueError(f"{number} {name} {error}") from error
            stats["checked", "open" if data[12] else "closed"] += 1
        else:
            if state == "repair" or not data[0] or min(data[4:6]) <= 0:
                raise ValueError(f"invalid body for {number} {name}")
            if expected:
                if not math.isclose(expected, data[5], rel_tol=1e-8):
                    raise ValueError(f"volume mismatch for {number} {name} {data[5]} != {expected}")
                stats["checked", "volume"] += 1
    return stats, hashlib.sha256(run.stdout.encode()).digest()


def main():
    """Run both operations for every model and checksum the complete ordered results."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=Path)
    parser.add_argument("--models", type=int, default=100000)
    parser.add_argument("--jobs", type=int, default=4)
    args = parser.parse_args()
    if min(args.jobs, args.models) <= 0:
        parser.error("positive model and worker counts required")
    records = models(args.models)
    stats = collections.Counter()
    seen = set()
    digest = hashlib.sha256()
    with concurrent.futures.ThreadPoolExecutor(args.jobs) as pool:
        for _ in range(0, args.models, args.jobs * 256):
            tasks = []
            for _ in range(args.jobs):
                batch = list(itertools.islice(records, 256))
                if batch:
                    for _, _, points, faces, _ in batch:
                        seen.add(hashlib.sha256(repr((points, faces)).encode()).digest())
                    tasks.append(pool.submit(verify, args.binary, batch))
            for task in tasks:
                counts, output = task.result()
                stats.update(counts)
                digest.update(output)
    if len(seen) != args.models:
        raise ValueError(f"only {len(seen)} unique inputs")
    print(f"unique={len(seen)} sha256={digest.hexdigest()}")
    for (group, key), value in sorted(stats.items()):
        print(group, key, value)


if __name__ == "__main__":
    main()
