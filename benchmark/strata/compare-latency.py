"""Validate full namespace traces and paired LOG writeback trials before reporting latencies."""

import argparse
import csv
import math
from collections import defaultdict
from pathlib import Path
from statistics import median


def records(path: Path) -> list[dict]:
    """Reject nonnumeric counters, missing cells and nonfinite measurements."""
    with path.open(newline="") as source:
        rows = list(csv.DictReader(source))
    for row in rows:
        for field, value in row.items():
            if value is None or field is None:
                raise ValueError(f"incomplete row in {path}")
            if field not in {"mode", "state"}:
                number = float(value)
                if not math.isfinite(number) or number < 0:
                    raise ValueError(f"invalid {field} in {path}")
                row[field] = number
    return rows


def scale(path: Path) -> list:
    """Require every batch, a successful full enumeration and three clean attaches."""
    rows = records(path)
    text = path.with_suffix(".txt").read_text().splitlines()
    if [row["end"] for row in rows] != list(range(1000, 10000001, 1000)):
        raise ValueError(f"incomplete batch trace in {path}")
    if "verified 10000000 files" not in text or not text[-1].startswith("clean_attach_ms 3 "):
        raise ValueError(f"incomplete validation for {path}")
    samples = sorted(row["batch_ms"] for row in rows)
    times = [samples[index - 1] for index in (5000, 9500, 9900, 9990, 9999, 10000)]
    totals = [round(sum(row[field] for row in rows) / 1000, 3)
              for field in ("merge_ms", "sync_ms", "read_ms", "write_ms")]
    traffic = [int(sum(row[field] for row in rows)) for field in ("read_bytes", "write_bytes")]
    worst = max(rows, key=lambda item: item["batch_ms"])
    return [path.stem, *times, int(worst["end"]), worst["sync_ms"], worst["merge_ms"],
            *totals, *traffic, sum(ms >= 1000 for ms in samples)]


def pressure(path: Path) -> list[list]:
    """Match seeds per policy, distinguish aggregate stall counts from sample medians."""
    by_case = defaultdict(list)
    modes = ["ordered", "buffered"]
    if path.stem.endswith("-release"):
        modes.extend(("sqlite", "apfs"))
    expected = {(mode, files, state, trial) for mode in modes for files in (8, 64)
                for state in ("warm", "reopen") if mode != "apfs" or state == "warm"
                for trial in range(1, 4)}
    for row in records(path):
        key = row["mode"], row["files"], row["state"], row["trial"]
        if key not in expected:
            raise ValueError(f"duplicated or unexpected trial {key} in {path}")
        expected.remove(key)
        if not (row["pairs"] == 65536
                and 0 < row["full_pairs_s"] <= row["front_pairs_s"]
                and row["p50_us"] <= row["p99_us"] <= row["p999_us"]
                <= row["p9999_us"] <= row["max_us"]
                and row["stalls_10ms"] <= row["stalls_1ms"] <= row["pairs"]
                and row["total_syncs"] > row["early_syncs"]
                and (row["early_syncs"] > 0) == (row["mode"] != "apfs")
                and (row["mode"] == "buffered" or not row["wal_appends"])):
            raise ValueError(f"inconsistent counters in {path} for {key}")
        by_case[row["mode"], int(row["files"]), row["state"]].append(row)
        by_case[row["mode"], 0, "all"].append(row)
    if expected:
        raise ValueError(f"missing samples in {path}: {expected}")
    result = []
    for key, rows in sorted(by_case.items()):
        mids = [round(median(r[k] for r in rows), 3) for k in
                ("full_pairs_s", "front_pairs_s", "p99_us", "p999_us", "p9999_us",
                 "flush_ms", "volume_bytes")]
        counts = [int(sum(r[k] for r in rows)) for k in
                  ("pairs", "stalls_1ms", "stalls_10ms", "early_syncs", "wal_appends")]
        result.append([path.stem, *key, len(rows), *mids, max(r["max_us"] for r in rows),
                       *counts, round(sum(r["stall_ms"] for r in rows), 3)])
    return result


def main() -> None:
    """Produce deterministic summaries from the raw trial directory."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path)
    args = parser.parse_args()
    root = args.directory
    batches = [scale(root / f"scale-{case}.csv") for case in ("before", "release")]
    trials = []
    for label in ("release", "eight"):
        for cache in ("pressure", "small"):
            path = root / f"{cache}-{label}.csv"
            if label == "release" or path.exists():
                trials.extend(pressure(path))
    with (root / "batches.csv").open("w", newline="") as out:
        writer = csv.writer(out, lineterminator="\n")
        writer.writerow(("source", "p50_ms", "p95_ms", "p99_ms", "p999_ms", "p9999_ms",
                         "max_ms", "slowest_end", "slowest_sync_ms", "slowest_merge_ms",
                         "merge_s", "sync_s", "read_s", "write_s", "read_bytes",
                         "write_bytes", "batches_1s"))
        writer.writerows(batches)
    with (root / "latency.csv").open("w", newline="") as out:
        writer = csv.writer(out, lineterminator="\n")
        writer.writerow(("source", "mode", "files", "state", "samples", "full_pairs_s",
                         "front_pairs_s", "p99_us", "p999_us", "p9999_us", "flush_ms",
                         "volume_bytes", "worst_us", "pairs", "stalls_1ms", "stalls_10ms",
                         "early_syncs", "wal_appends", "stall_ms"))
        writer.writerows(trials)


if __name__ == "__main__":
    main()
