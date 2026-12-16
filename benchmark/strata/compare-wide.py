"""Check all trials of the alternating multi-file workload and report barriers separately."""

from collections import defaultdict
import argparse
import csv
import math
from pathlib import Path
import statistics


FILES = (64, 65, 128, 256, 512, 1024, 2048, 2049, 4096, 4097, 8192, 16384, 16385, 32768,
         32769, 65536)
STATES = ("warm", "reopen")
PAIRS = {n: 8192 if n <= 8192 else 32768 if n <= 32768 else 65536 for n in FILES}
TRIALS = (1, 2, 3)
METRICS = ("front_pairs_s", "full_pairs_s", "flush_ms", "p50_us", "p99_us", "max_us",
           "early_syncs", "total_syncs", "wal_appends")


def number(value):
    """Reject truncated measurements and non-finite counters."""
    result = float(value)
    if not math.isfinite(result) or result < 0:
        raise ValueError(f"invalid measurement {value!r}")
    return result


def upstream(path):
    """Each LayerFS trial includes write/read timing, tail latency and a final image check."""
    samples = defaultdict(list)
    for line in path.read_text().splitlines():
        name, value = line.split()
        metric, files, count = name.split("-")
        if int(count) != PAIRS.get(int(files)):
            raise ValueError(name)
        samples[int(files), metric].append(number(value))
    keys = {(n, metric) for n in FILES for metric in ("mixed", "p50", "p99", "max")}
    if set(samples) != keys or any(len(values) != len(TRIALS) for values in samples.values()):
        raise ValueError(f"incomplete LayerFS matrix {path}")
    for n in FILES:
        for i in range(len(TRIALS)):
            if (not samples[n, "mixed"][i] or not
                    samples[n, "p50"][i] <= samples[n, "p99"][i] <= samples[n, "max"][i]):
                raise ValueError(f"invalid LayerFS trial {n} {i}")
    return {key: statistics.median(values) for key, values in samples.items()}


def local(path, mode="default", files=FILES):
    """Require a distinct trial number, successful final sync and plausible timings."""
    samples = {}
    with path.open(newline="") as stream:
        for row in csv.DictReader(stream):
            key = int(row["files"]), row["state"], int(row["trial"])
            count = PAIRS.get(key[0])
            if key in samples or int(row["pairs"]) != count or row["mode"] != mode:
                raise ValueError(f"wrong or duplicate trial {path} {key}")
            values = {k: number(row[k]) for k in METRICS}
            if (not 0 < values["full_pairs_s"] <= values["front_pairs_s"] or
                    not values["p50_us"] <= values["p99_us"] <= values["max_us"] or
                    not values["total_syncs"] > values["early_syncs"]):
                raise ValueError(f"invalid timing or sync counts {path} {key}")
            elapsed = count * 1000 / values["full_pairs_s"] - count * 1000 / values["front_pairs_s"]
            if abs(elapsed - values["flush_ms"]) > 0.01:
                raise ValueError(f"inconsistent Flush measurement {path} {key}")
            samples[key] = values
    if set(samples) != {(n, state, trial) for n in files for state in STATES for trial in TRIALS}:
        raise ValueError(f"incomplete Strata matrix {path}")
    return {(n, state): {k: statistics.median(samples[n, state, trial][k] for trial in TRIALS)
                         for k in METRICS} for n in files for state in STATES}


def report(layer, strata, output):
    """Gate only matched warm starts. A fresh Strata open has no equivalent upstream reset."""
    other = upstream(layer)
    ours = local(strata)
    failures = []
    with output.open("w", newline="") as stream:
        writer = csv.writer(stream, lineterminator="\n")
        writer.writerow(("files", "state", "pairs", "layer_pairs_s", "layer_p99_us", *METRICS,
                         "front_ratio", "full_vs_layer_front"))
        for (n, state), metrics in ours.items():
            speed = other[n, "mixed"]
            ratio = metrics["front_pairs_s"] / speed
            writer.writerow((n, state, PAIRS[n], speed, other[n, "p99"], *metrics.values(),
                             round(ratio, 6), round(metrics["full_pairs_s"] / speed, 6)))
            if state == "warm" and ratio < 3:
                failures.append(f"wide/{n}")
    return failures


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("layer", type=Path)
    parser.add_argument("strata", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    missed = report(args.layer, args.strata, args.output)
    if missed:
        raise SystemExit("Target missed on " + ", ".join(missed))
