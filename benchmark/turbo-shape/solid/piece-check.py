"""Compare native face witnesses and multi-plane imprints with pinned external kernels."""

import argparse
import hashlib
import json
from pathlib import Path
import statistics
import subprocess


def run(path, *args):
    return subprocess.run([path, *args], check=True, capture_output=True)


def timed(path, expected):
    result = run(path, "--emit")
    if result.stdout != expected:
        raise ValueError(f"split face or corner mismatch in {path}")
    prefix, elapsed = result.stderr.split()
    if prefix != b"split_ns":
        raise ValueError(result.stderr)
    return int(elapsed)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("smlib", "solidcore", "points_serial", "points_tbb",
                 "split_serial", "split_tbb", "output"):
        parser.add_argument(name, type=Path)
    args = parser.parse_args()
    points = run(args.smlib).stdout
    if len(points.splitlines()) != 12288:
        raise ValueError("missing SMLib witness")
    for path in (args.points_serial, args.points_tbb):
        if run(path).stdout != points:
            raise ValueError(f"internal point mismatch in {path}")

    pieces = run(args.solidcore).stdout
    if len(pieces.splitlines()) != 1024 or pieces.count(b"|") != 15360:
        raise ValueError("unexpected SolidCore piece count")
    paths = {"solidcore": args.solidcore, "serial": args.split_serial, "tbb": args.split_tbb}
    samples = {name: [] for name in paths}
    for path in paths.values():
        timed(path, pieces)
    for i in range(9):
        order = list(paths)[i % 3:] + list(paths)[:i % 3]
        for name in order:
            samples[name].append(timed(paths[name], pieces))
    medians = {name: statistics.median(values) for name, values in samples.items()}
    report = {
        "smlib": "3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5",
        "solidcraft": "2e34587e1c246dbce92b509ae07a7022344798c8",
        "points": len(points.splitlines()),
        "boxes": len(pieces.splitlines()),
        "faces": pieces.count(b"|"),
        "matching_sha256": {"points": hashlib.sha256(points).hexdigest(),
                            "pieces": hashlib.sha256(pieces).hexdigest()},
        "split_ns": samples,
        "median_ns": medians,
        "ratio": {k: medians["solidcore"] / medians[k] for k in ("serial", "tbb")},
    }
    print(medians, report["ratio"])
    args.output.write_text(json.dumps(report, indent=2) + "\n")


if __name__ == "__main__":
    main()
