"""Measure complete requested collections over an unchanged live graph."""

import argparse
import csv
from pathlib import Path
from statistics import median

from compare import java_command, run_timed


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("cpp", type=Path)
    parser.add_argument("go", type=Path)
    parser.add_argument("report", type=Path)
    parser.add_argument("--java", type=Path, help="Directory containing MemoraBench.class")
    parser.add_argument("--roots", type=int, default=131072)
    parser.add_argument("--depth", type=int, default=8)
    parser.add_argument("--cycles", type=int, default=12)
    parser.add_argument("--trials", type=int, default=7)
    args = parser.parse_args()
    dims = [args.roots, args.depth, args.cycles]
    if min(*dims, args.trials) < 1:
        parser.error("all dimensions must be positive")
    jobs = {f"memora-{n or 'auto'}": [str(args.cpp.resolve()), str(n), *map(str, dims)]
            for n in (1, 2, 4, 0)}
    jobs["go"] = [str(args.go.resolve()), *map(str, dims)]
    if args.java:
        jobs["java"] = java_command(args.java, 4, "mark", *dims)
    times = {mode: [] for mode in jobs}
    with args.report.open("w", newline="") as file:
        writer = csv.writer(file)
        writer.writerow(["roots", "depth", "requests", "trial", "mode", "seconds",
                         "cycles", "parallel_cycles", "helper_blocks", "rss_bytes"])
        for trial in range(args.trials + 1):
            order = list(jobs)
            offset = trial % len(order)
            for mode in order[offset:] + order[:offset]:
                # run_timed sets GOMAXPROCS to the input plus one.
                row, rss = run_timed(jobs[mode], 3)
                seconds = float(row[0])
                cycles, parallel, blocks = map(int, row[1:])
                if cycles < args.cycles:
                    raise RuntimeError(f"missing full collection in {mode}")
                if trial:
                    times[mode].append(seconds)
                    if mode in ("go", "java"):
                        parallel = blocks = None
                    writer.writerow([*dims, trial, mode, seconds, cycles, parallel, blocks, rss])
            file.flush()
    for mode in times:
        print(f"{mode} {median(times[mode]) * 1000 / args.cycles:.3f} ms/collection")


if __name__ == "__main__":
    main()
