"""Compare independent 32-byte objects with fresh allocation and storage reuse."""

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
    parser.add_argument("--trials", type=int, default=8)
    parser.add_argument("--objects", type=int, default=2097152)
    args = parser.parse_args()
    if args.trials < 1 or args.objects < 4096:
        parser.error("use at least one trial and 4096 objects")
    modes = ["system", "go", "local", "batch-fresh", "system-reuse", "go-reuse", "batch"]
    if args.java:
        modes.extend(["java", "java-reuse"])
    with args.report.open("w", newline="") as file:
        writer = csv.writer(file)
        writer.writerow(["width", "threads", "objects_per_worker", "trial", "mode",
                         "wall_seconds", "summed_allocation_seconds", "cycles", "rss_bytes", "recycled"])
        for width in (256, 4096):
            rounds = args.objects // width
            for threads in (1, 4, 8):
                times = {name: [] for name in modes}
                costs = {name: [] for name in modes}
                for trial in range(args.trials + 1):
                    offset = trial % len(modes)
                    for mode in modes[offset:] + modes[:offset]:
                        dims = [threads, width, rounds]
                        if mode.startswith("java"):
                            kind = "reuse" if mode.endswith("reuse") else "alloc"
                            command = java_command(args.java, threads + 1, kind, *dims)
                        elif mode.startswith("go"):
                            command = [str(args.go.resolve()), *map(str, dims)]
                            if mode.endswith("reuse"):
                                command.append("reuse")
                        else:
                            command = [str(args.cpp.resolve()), mode, *map(str, dims)]
                        values, rss = run_timed(command, threads)
                        wall, allocation, cycles, *recycled = map(float, values)
                        if trial:
                            times[mode].append(wall)
                            costs[mode].append(allocation)
                            writer.writerow([width, threads, width * rounds, trial, mode,
                                             wall, allocation, int(cycles), rss,
                                             int(recycled[0]) if recycled else None])
                file.flush()
                for name in modes:
                    total = width * rounds * threads
                    ns = median(costs[name]) * 1e9 / total
                    rate = total / median(times[name]) / 1e6
                    print(f"{width:4} {threads} {name:6} {ns:.2f} ns {rate:.1f} M/s", flush=True)


if __name__ == "__main__":
    main()
