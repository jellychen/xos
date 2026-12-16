"""Check independent writer trials and report medians for foreground and durable throughput."""

import argparse
import csv
import itertools
import math
import sys
from pathlib import Path
from statistics import median


def load(path: Path) -> dict:
    """Require all three repetitions of each shape and check the timing identity."""
    data = {}
    with path.open(newline="") as source:
        for row in csv.DictReader(source):
            writers, files, pairs, trial = (int(row[key]) for key in ("writers", "files", "pairs", "trial"))
            key = (writers, files, row["state"], trial)
            if key in data or row["mode"] != "default" or pairs != {1: 65536, 2: 128}[writers]:
                raise ValueError(f"unexpected trial {key} in {path}")
            values = {name: float(value) for name, value in row.items() if name not in ("mode", "state")}
            if not all(math.isfinite(value) and value >= 0 for value in values.values()):
                raise ValueError(f"invalid measurements for {key}")
            if not (values["p50_us"] <= values["p99_us"] <= values["max_us"]):
                raise ValueError(f"inconsistent latency for {key}")
            if not (0 < values["full_pairs_s"] <= values["front_pairs_s"]):
                raise ValueError(f"inconsistent throughput for {key}")
            elapsed = 1000 * pairs * (1 / values["full_pairs_s"] - 1 / values["front_pairs_s"])
            if abs(elapsed - values["flush_ms"]) > 0.02 or values["total_syncs"] <= values["early_syncs"]:
                raise ValueError(f"missing or inconsistent durability boundary for {key}")
            data[key] = values
    expected = set(itertools.product((1, 2), (1, 8), ("warm", "reopen"), range(1, 4)))
    if data.keys() != expected:
        raise ValueError(f"incomplete matrix in {path}")
    return data


def main() -> None:
    """Compare medians of matching traces without pooling warm and reopened handles."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("before", type=Path)
    parser.add_argument("after", type=Path)
    args = parser.parse_args()
    runs = [load(args.before), load(args.after)]
    fields = ("front_pairs_s", "full_pairs_s", "p50_us", "p99_us", "max_us",
              "flush_ms", "early_syncs", "total_syncs")
    report = csv.writer(sys.stdout, lineterminator="\n")
    report.writerow(["writers", "files", "state", "pairs"] +
                    [prefix + name for prefix in ("before_", "after_") for name in fields] +
                    ["through_flush_ratio"])
    for shape in itertools.product((2, 1), (1, 8), ("warm", "reopen")):
        samples = [[median(run[shape + (i,)][field] for i in range(1, 4)) for field in fields]
                   for run in runs]
        ratio = samples[1][1] / samples[0][1]
        report.writerow([*shape, 128 if shape[0] == 2 else 65536,
                         *samples[0], *samples[1], f"{ratio:.2f}"])


if __name__ == "__main__":
    main()
