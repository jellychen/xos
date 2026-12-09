"""Compare identical allocation workloads that differ only in the linked allocator."""

import argparse
import statistics
import subprocess


def main() -> None:
    """Warm up both executables, then compare medians of alternating runs."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--rounds", type=int, default=7)
    args = parser.parse_args()
    if args.rounds < 1:
        parser.error("--rounds must be positive")

    allocators = ("system", "mimalloc")
    for allocator in allocators:
        subprocess.run(["xmake", "build", f"mimalloc_bench_{allocator}"], check=True)

    checksums = {}
    samples = {allocator: {} for allocator in allocators}
    for round_index in range(args.rounds + 1):
        order = allocators if round_index % 2 == 0 else reversed(allocators)
        for allocator in order:
            output = subprocess.check_output(
                ["xmake", "run", "-q", f"mimalloc_bench_{allocator}"], text=True
            )
            for row in output.splitlines():
                workload, time_ms, checksum = row.split()
                if checksums.setdefault(workload, checksum) != checksum:
                    raise RuntimeError(f"Workload {workload} produced inconsistent results")
                if round_index:
                    samples[allocator].setdefault(workload, []).append(float(time_ms))

    print(f"Median of {args.rounds} runs per allocator       system      mimalloc    elapsed change")
    for workload in checksums:
        system = statistics.median(samples["system"][workload])
        mimalloc = statistics.median(samples["mimalloc"][workload])
        change = (mimalloc / system - 1) * 100
        print(f"{workload:37s} {system:8.2f} ms   {mimalloc:8.2f} ms   {change:+6.1f}%")


if __name__ == "__main__":
    main()
