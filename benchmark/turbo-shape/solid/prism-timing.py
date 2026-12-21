"""Time only the sweep call. Check every timed output independently before recording it."""

import argparse
import csv
import os
from pathlib import Path
from statistics import median
import subprocess
import tempfile

from prisms import compare, generate


def elapsed(program, inputs, output):
    """Both programs initialize the sketch ahead of timing and inspect the result afterwards."""
    with inputs.open("rb") as source, output.open("wb") as results:
        process = subprocess.run([program], stdin=source, stdout=results, stderr=subprocess.PIPE,
                                 env={**os.environ, "RAYON_NUM_THREADS": "1"}, check=True)
    name, ns = process.stderr.split()
    if name != b"sweep_ns" or int(ns) <= 0:
        raise ValueError(f"Invalid timing for {program}")
    return int(ns)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("reference", type=Path)
    parser.add_argument("candidate", type=Path)
    parser.add_argument("report", type=Path)
    parser.add_argument("--count", type=int, default=2048)
    parser.add_argument("--batches", type=int, default=6)
    args = parser.parse_args()
    if not 1 <= args.count <= 100000 or not 1 <= args.batches <= 50:
        raise ValueError("Invalid batch size or count")
    rows = []
    with tempfile.TemporaryDirectory() as tmp:
        inputs, rust, cpp = (Path(tmp) / name for name in ("profiles", "rust", "cpp"))
        with inputs.open("w") as stream:
            generate(stream, args.count)
        for batch in range(args.batches + 1):
            times = {}
            order = [(args.reference, rust), (args.candidate, cpp)]
            if batch % 2:
                order.reverse()
            for exe, output in order:
                times[output] = elapsed(exe, inputs, output)
            proof = compare(rust, cpp, args.count)
            if proof["first_failure"]:
                raise RuntimeError(proof["first_failure"])
            rows.append([batch, args.count, order[0][1].name, times[rust], times[cpp]])
    with args.report.open("w", newline="") as stream:
        writer = csv.writer(stream, lineterminator="\n")
        writer.writerow(["batch", "count", "first", "rust_sweep_ns", "cpp_sweep_ns"])
        writer.writerows(rows)
    for i, key in enumerate(("rust", "cpp"), 3):
        print(key, median(row[i] for row in rows[1:]) / 1e3 / args.count, "us per extrusion")


if __name__ == "__main__":
    main()
