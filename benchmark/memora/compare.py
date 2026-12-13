"""Alternate built binaries, capture raw process data and report median throughput."""

import argparse
import csv
import os
from pathlib import Path
from statistics import median
import subprocess
import sys
import tempfile


def run_timed(command, threads):
    """Measure peak process RSS on Darwin and Linux without sampling the hot loop."""
    values, rss, _ = run_measured(command, threads)
    return values, rss


def run_measured(command, threads):
    """Also capture CPU seconds over the process lifetime when wait4 is available."""
    environment = dict(os.environ, GOMAXPROCS=str(threads + 1), GOGC="100", GOMEMLIMIT="off")
    rss = cpu = None
    with tempfile.TemporaryFile() as output:
        with subprocess.Popen(command, stdout=output, env=environment) as process:
            if hasattr(os, "wait4") and sys.platform in ("darwin", "linux"):
                _, status, usage = os.wait4(process.pid, 0)
                process.returncode = os.waitstatus_to_exitcode(status)
                cpu = usage.ru_utime + usage.ru_stime
                rss = usage.ru_maxrss * (1 if sys.platform == "darwin" else 1024)
            if process.wait():
                raise RuntimeError(f"{command} exited with {process.returncode}")
        output.seek(0)
        return output.read().split(), rss, cpu


def java_command(classes, processors, mode, *parameters):
    """Use a warmed G1 VM. Set PATH to the desired JDK before running the driver."""
    return ["java", "-XX:+UseG1GC", f"-XX:ActiveProcessorCount={processors}",
            "-cp", str(classes.resolve()), "MemoraBench", mode, *map(str, parameters)]


def measure(binary, threads, count, anchors, java=False):
    """Run one atomic replacement workload."""
    command = [str(binary.resolve()), str(threads), str(count), str(anchors)]
    if java:
        command = java_command(binary, threads + 1, "graph", threads, count, anchors)
    values, rss = run_timed(command, threads)
    seconds, cycles, heap_bytes, pause, *counts = values
    telemetry = (None, None) if java else (int(heap_bytes), int(pause))
    return float(seconds), int(cycles), *telemetry, rss, *(map(int, counts) if counts else (None, None))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("memora", type=Path)
    parser.add_argument("go", type=Path)
    parser.add_argument("report", type=Path)
    parser.add_argument("--java", type=Path, help="Directory containing MemoraBench.class")
    parser.add_argument("--baseline", type=Path, help="Earlier Memora binary with the same workload")
    parser.add_argument("--rounds", type=int, default=7)
    parser.add_argument("--count", type=int, default=3000000)
    args = parser.parse_args()
    binaries = {"memora": args.memora, "go": args.go}
    if args.java:
        binaries["java"] = args.java
    if args.baseline:
        binaries["previous"] = args.baseline
    if args.rounds < 1 or args.count < 3:
        parser.error("use at least one round and three operations")
    with args.report.open("w", newline="") as file:
        writer = csv.writer(file)
        writer.writerow(["anchors", "threads", "per_worker", "trial", "runtime", "seconds",
                         "cycles", "span_peak_or_go_heap_sys", "max_pause_ns", "rss_bytes",
                         "memora_pauses", "memora_pauses_ge_1ms"])
        for anchors in (1024, 8192, 0):
            for threads in (1, 4, 8):
                times = {name: [] for name in binaries}
                count = args.count if anchors else args.count // 3
                for trial in range(args.rounds + 1):
                    # Rotate all three positions instead of always measuring Go in the middle.
                    order = list(binaries)
                    offset = trial % len(order)
                    for name in order[offset:] + order[:offset]:
                        row = measure(binaries[name], threads, count, anchors, name == "java")
                        if trial:
                            times[name].append(row[0])
                            writer.writerow([anchors, threads, count, trial, name, *row])
                file.flush()
                ratio = median(times["go"]) / median(times["memora"])
                line = f"anchors={anchors} workers={threads} vs_go={ratio:.3f}"
                if args.baseline:
                    previous = median(times["previous"]) / median(times["memora"])
                    line += f" vs_previous={previous:.3f}"
                if args.java:
                    line += f" vs_g1={median(times['java']) / median(times['memora']):.3f}"
                print(line, flush=True)


if __name__ == "__main__":
    main()
