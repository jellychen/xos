"""Alternate two C++ Release builds on identical repair streams, enforcing byte equality."""

import argparse
import hashlib
from pathlib import Path
import re
import runpy
import statistics
import subprocess


def measure(binary, inputs):
    """Read only the accumulated kernel time; parsing and validation are outside the timer."""
    run = subprocess.run([binary, "--compare"], input=inputs, capture_output=True, check=True)
    timing = re.fullmatch(rb"mesh_fit_us=([\d.e+-]+)\s*", run.stderr)
    if not timing or run.stdout.count(b"\n") != inputs.count(b"\n"):
        raise ValueError(f"incomplete results from {binary}")
    return float(timing[1]) / 1000., hashlib.sha256(run.stdout).hexdigest()


def main():
    """Keep the deliberately different collinear disposition in correctness tests only."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("before", type=Path)
    parser.add_argument("after", type=Path)
    args = parser.parse_args()
    suite = runpy.run_path(str(Path(__file__).with_name("mesh-fit-check.py")))
    closed = {"box", "reversed", "tetra", "tri-prism", "frustum", "round-8",
              "round-16", "round-32", "through-bore", "separated", "tilted", "translated",
              "inward-cavity", "oriented-island", "ellipse", "deformed"}
    repairs = [row for row in suite["cases"](32) if row[1] == "R" and row[0] != "collinear"]
    for group, rows in (("closed", [r for r in repairs if r[0] in closed]), ("mixed", repairs)):
        inputs = suite["encode"](rows).encode() * 4
        samples = [[], []]
        signatures = set()
        for i in range(7):
            for j in ((0, 1) if i % 2 == 0 else (1, 0)):
                elapsed, digest = measure((args.before, args.after)[j], inputs)
                signatures.add(digest)
                if len(signatures) != 1:
                    raise ValueError(f"{group} results changed")
                if i:
                    samples[j].append(elapsed)
        before, after = map(statistics.median, samples)
        print(group, len(rows) * 4, signatures.pop(), samples)
        print(f"median_ms={before:.3f}/{after:.3f} speedup={before/after:.3f}")


if __name__ == "__main__":
    main()
