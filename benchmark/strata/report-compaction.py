"""Validate the compact-crash shards before publishing any aggregate."""

import argparse
import csv
from pathlib import Path
import re


JOBS = ("direct", "queued", "live", "two-slices")
EVENTS = (
    "before_read", "after_read", "before_write", "after_write",
    "before_sync", "after_sync", "before_truncate", "after_truncate",
    "partial_write", "completed",
)


def validate(root, shards, trials):
    """Require every calibrated hit, its recovered length and the scheduled second opens."""
    expected = {root / f"part-{index}.csv" for index in range(1, shards + 1)}
    if set(root.glob("part-*.csv")) != expected:
        raise ValueError("unexpected shard list")
    counts = {job: [0] * len(EVENTS) for job in JOBS}
    resumed = dict.fromkeys(JOBS, 0)
    retries = dict.fromkeys(JOBS, 0)
    for path in sorted(expected):
        with path.open(newline="") as stream:
            rows = csv.DictReader(stream)
            for index in range(trials):
                row = next(rows, None)
                job = JOBS[index % 10 // 3]
                if not row or int(row["trial"]) != index or row["job"] != job:
                    raise ValueError(f"{path} missing or unexpected trial {index}")
                event = int(row["event"])
                ordinal, available = int(row["ordinal"]), int(row["available"])
                if not 0 <= event < len(EVENTS) or not 1 <= ordinal <= available:
                    raise ValueError(f"{path} invalid event at trial {index}")
                if event == 9 and available != 1:
                    raise ValueError(f"{path} invalid completion count at trial {index}")
                if int(row["host_length"]) <= 0 or int(row["resumed"]) != int(index % 37 == 0):
                    raise ValueError(f"{path} bad recovery record at trial {index}")
                counts[job][event] += 1
                resumed[job] += int(row["resumed"])
            if next(rows, None) is not None:
                raise ValueError(f"{path} extra trial")
        for line in path.with_suffix(".err").read_text().splitlines():
            match = re.fullmatch(r"unreached job=(\S+) event=[0-8] ordinal=(\d+) actual=(\d+)", line)
            if not match or int(match[2]) <= int(match[3]):
                raise ValueError(f"{path} unexpected diagnostic {line}")
            retries[match[1]] += 1
    if not all(all(values) for values in counts.values()):
        raise ValueError("missing operation or cut type")
    for job in JOBS:
        yield (job, *counts[job], sum(counts[job]), resumed[job], retries[job])


def main():
    """Emit a new CSV only after a successful check of all inputs."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--shards", type=int, default=20)
    parser.add_argument("--trials", type=int, default=5000)
    args = parser.parse_args()
    rows = list(validate(args.root, args.shards, args.trials))
    totals = tuple(map(sum, zip(*(row[1:] for row in rows))))
    with args.output.open("w", newline="") as stream:
        writer = csv.writer(stream, lineterminator="\n")
        writer.writerow(("job", *EVENTS, "verified", "resumed", "excluded"))
        writer.writerows(rows)
        writer.writerow(("total", *totals))
    print(f"Verified {totals[-3]} kills, {totals[-2]} second opens, {totals[-1]} excluded retries")


if __name__ == "__main__":
    main()
