"""Measure CPU and elapsed time for fixed GC, sharing and optional publication workloads."""

import argparse
import csv
from pathlib import Path
from statistics import median

from compare import run_measured


def workloads(publication):
    """Yield the scenario, iterations per worker, worker count and retained anchor count."""
    for mode, count in (("idle", 250), ("native", 1000000), ("requests", 1000000),
                        ("manual", 20000), ("sparse", 5000), ("dense", 30)):
        yield mode, count, 1, None
    for mode in ("strong", "weak"):
        for workers in (1, 4, 8):
            yield mode, 300000, workers, None
    if publication:
        for anchors in (1024, 8192, 0):
            for workers in (1, 4, 8):
                yield "publish", 3000000 if anchors else 1000000, workers, anchors


def measure(binaries, mode, count, workers, anchors):
    """Keep interval CPU separate from startup, verification and process teardown."""
    cpu, publication = binaries
    if mode == "publish":
        command = [str(publication.resolve()), str(workers), str(count), str(anchors)]
        values, rss, process_cpu = run_measured(command, workers)
        elapsed, cycles, peak, pause, pauses, slow = values
        return (float(elapsed), None, process_cpu, int(cycles), None, None, int(peak), rss,
                int(pause), int(pauses), int(slow))
    command = [str(cpu.resolve()), mode, str(count)]
    if mode in ("strong", "weak"):
        command.append(str(workers))
    values, rss, process_cpu = run_measured(command, workers)
    elapsed, interval_cpu, cycles, parallel, blocks, peak = values
    return (float(elapsed), float(interval_cpu), process_cpu, int(cycles), int(parallel),
            int(blocks), int(peak), rss, None, None, None)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("cpu", type=Path, help="Path to memora_cpu")
    parser.add_argument("report", type=Path)
    parser.add_argument("--publication", type=Path, help="Also run memora_bench")
    parser.add_argument("--baseline", type=Path, help="Same CPU benchmark linked to an older library")
    parser.add_argument("--baseline-publication", type=Path, help="Earlier memora_bench binary")
    parser.add_argument("--rounds", type=int, default=9)
    args = parser.parse_args()
    if args.rounds < 1:
        parser.error("use at least one measurement round")
    if bool(args.baseline_publication) != bool(args.publication and args.baseline):
        parser.error("provide --baseline-publication exactly when comparing both benchmarks")
    versions = {"current": (args.cpu, args.publication)}
    if args.baseline:
        versions["previous"] = (args.baseline, args.baseline_publication)
    with args.report.open("w", newline="") as file:
        writer = csv.writer(file)
        writer.writerow(["mode", "per_worker_or_idle_ms", "workers", "anchors", "trial", "version",
                         "elapsed_seconds", "interval_cpu_seconds", "process_cpu_seconds", "cycles",
                         "parallel_cycles", "helper_blocks", "peak_span_bytes", "peak_rss_bytes",
                         "max_pause_ns", "pauses", "pauses_ge_1ms"])
        for case in workloads(args.publication):
            samples = {name: [] for name in versions}
            for trial in range(args.rounds + 1):
                order = list(versions)
                if trial % 2:
                    order.reverse()
                for name in order:
                    data = measure(versions[name], *case)
                    if trial:
                        samples[name].append(data)
                        writer.writerow([*case, trial, name, *data])
            file.flush()
            for name, rows in samples.items():
                wall = median(row[0] for row in rows)
                index = 2 if case[0] == "publish" else 1
                cpu = [row[index] for row in rows if row[index] is not None]
                total = f"{1000 * median(cpu):.3f}" if cpu else "n/a"
                print(*case, name, f"elapsed_ms={1000 * wall:.3f} cpu_ms={total}", flush=True)


if __name__ == "__main__":
    main()
