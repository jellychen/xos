"""Alternate two Strata writeback builds on identical cache pressure and Flush trials."""

import argparse
import csv
import math
from pathlib import Path
import subprocess
import tempfile


def main():
    """Keep one checked row per independent volume, including the slowest writes."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("before", type=Path)
    parser.add_argument("after", type=Path)
    parser.add_argument("report", type=Path)
    parser.add_argument("--rounds", type=int, default=100)
    parser.add_argument("--first-seed", type=int, default=8201)
    args = parser.parse_args()
    if min(args.rounds, args.first_seed) < 1 or args.first_seed + args.rounds > 2**31:
        parser.error("Use a positive trial count and 32-bit positive seeds")
    engines = [("before", args.before.resolve(strict=True)), ("after", args.after.resolve(strict=True))]
    with args.report.open("x", newline="") as stream, tempfile.TemporaryDirectory(
            dir=args.report.parent) as scratch:
        writer = csv.writer(stream, lineterminator="\n")
        writer.writerow("build seed write_p99_us write_max_us foreground_us flush_us total_us verified".split())
        for trial in range(args.rounds):
            seed = str(args.first_seed + trial)
            for build, binary in engines:
                text = subprocess.check_output([binary, scratch, "tail", seed], cwd=scratch,
                                               timeout=120, text=True)
                row, = csv.reader(text.splitlines())
                if len(row) != 7 or row[0] != seed or row[-1] != "pass":
                    raise ValueError(f"Unverified result {build} {seed}")
                times = list(map(float, row[1:-1]))
                p99, peak, front, flush, total = times
                if (not all(math.isfinite(x) and x >= 0 for x in times)
                        or not p99 <= peak <= front or abs(front + flush - total) > 0.002):
                    raise ValueError(f"Invalid timings {build} {seed}")
                writer.writerow([build, *row])
                stream.flush()
            engines.reverse()


if __name__ == "__main__":
    main()
