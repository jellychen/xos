"""Verify complete fault matrices and summarize only confirmed child deaths and recoveries."""

import argparse
import csv
import math
import statistics
import sys
from collections import Counter, defaultdict
from pathlib import Path


MODES = ("sqlite", "log", "wal")
JOBS = (
    "create", "folder", "rename", "delete", "truncate", "clear", "sparse", "batch",
    "snapshot", "rollback", "prune", "gc", "compact", "flush", "fsync", "pressure",
    "writeback", "shutdown", "attach", "read",
)
WORKERS = {"gc", "writeback", "shutdown"}
UNCHANGED = {"gc", "compact", "attach", "read"}
BUFFERED = {"flush", "fsync", "pressure", "writeback", "shutdown"}
BOUNDARIES = {
    "before-write", "after-write", "before-sync", "after-sync",
    "before-truncate", "after-truncate", "before-read", "after-read", "application",
}


def check_row(row: dict[str, str], number: int, cascade: bool = False) -> None:
    """Reject inconsistent kill, catalogue, durability or second-open evidence."""
    mode, job, event = row["mode"], row["job"], row["event"]
    target, point, delay = int(row["target"]), int(row["ordinal"]), int(row["delay_us"])
    if event in BOUNDARIES:
        valid = target == point and point > 0 and delay == 0
    elif event == "armed":
        valid = target == -1 and point == 0
    else:
        valid = event == "completed" and (target == -1 or target > point)
    if not valid or not 0 <= delay <= 2500:
        raise ValueError(f"invalid termination at trial {number}")

    state = int(row["state"])
    required = event == "completed" or (mode in {"wal", "default-wal"} and job in BUFFERED)
    if state not in {0, 1, 2} or (state == 2) != (job in UNCHANGED) or (required and not state):
        raise ValueError(f"illegal transaction outcome at trial {number}")
    expected = 2 + (job == "snapshot" and state == 1) - (job == "prune" and state == 1)
    if int(row["history"]) != expected:
        raise ValueError(f"invalid history at trial {number}")
    for key in ("journal", "worker", "rechecked"):
        if row[key] not in {"0", "1"}:
            raise ValueError(f"invalid flag {key} at trial {number}")
    if row["journal"] == "1" and mode != "sqlite":
        raise ValueError(f"unexpected external rollback journal at trial {number}")
    if row["worker"] == "1" and job not in WORKERS:
        raise ValueError(f"unexpected worker at trial {number}")
    repeated = cascade or job in WORKERS or job == "compact" or (number - 1) % 17 == 0
    duration = float(row["reopen_us"])
    if int(row["rechecked"]) != repeated or not math.isfinite(duration) or duration < 0:
        raise ValueError(f"invalid recovery evidence at trial {number}")


def load(directory: Path, shards: int, count: int, modes: list[str],
         cascade: bool = False) -> list[dict[str, str]]:
    """Require distinct seeds and complete randomly ordered blocks in each input file."""
    matrix = {(mode, job) for mode in modes for job in JOBS}
    rows = []
    seeds = set()
    if count <= 0 or count % len(matrix) or shards < 1:
        raise ValueError("expected a positive number of complete job matrices")
    for shard in range(1, shards + 1):
        with (directory / f"faults-{shard}.csv").open(newline="") as stream:
            trials = list(csv.DictReader(stream))
        if len(trials) != count or trials[0]["seed"] in seeds:
            raise ValueError(f"incomplete or repeated shard {shard}")
        seed = trials[0]["seed"]
        seeds.add(seed)
        block = set()
        for number, row in enumerate(trials, 1):
            if int(row["trial"]) != number or row["seed"] != seed:
                raise ValueError(f"out of order trial {number} in shard {shard}")
            check_row(row, number, cascade)
            block.add((row["mode"], row["job"]))
            if number % len(matrix) == 0:
                if block != matrix:
                    raise ValueError(f"missing scenario in shard {shard} at trial {number}")
                block.clear()
        rows.extend(trials)
    return rows


def summarize(rows: list[dict[str, str]]) -> list:
    """Count exact boundaries separately from timer races and post-completion deaths."""
    events = Counter(r["event"] for r in rows)
    states = Counter(r["state"] for r in rows)
    values = sorted(float(r["reopen_us"]) / 1000 for r in rows)
    images = sum(int(r["history"]) * (1 + int(r["rechecked"])) for r in rows)
    return [
        len(rows), sum(events[e] for e in BOUNDARIES), events["armed"], events["completed"],
        sum(int(r["worker"]) for r in rows), sum(int(r["journal"]) for r in rows),
        sum(int(r["rechecked"]) for r in rows), images,
        states["0"], states["1"], states["2"],
        f"{statistics.median(values):.3f}", f"{values[math.ceil(0.99 * len(values)) - 1]:.3f}",
        f"{values[-1]:.3f}",
    ]


def main() -> None:
    """Write aggregate, per-mode and per-job rows after checking the full sample."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path)
    parser.add_argument("--shards", type=int, default=6)
    parser.add_argument("--count", type=int, default=2400)
    parser.add_argument("--minimum", type=int, default=10000)
    parser.add_argument("--acknowledged", action="store_true")
    parser.add_argument("--cascade", action="store_true")
    parser.add_argument("--modes", nargs="+", choices=(*MODES, "default", "default-wal"),
                        default=list(MODES))
    args = parser.parse_args()
    rows = load(args.directory, args.shards, args.count, args.modes, args.cascade)
    if args.cascade:
        cuts = Counter()
        for shard in range(1, args.shards + 1):
            seed = rows[(shard - 1) * args.count]["seed"]
            with (args.directory / f"retries-{shard}.csv").open(newline="") as stream:
                retries = list(csv.DictReader(stream))
            if len(retries) != 3 * args.count:
                raise ValueError(f"missing recovery attempts in shard {shard}")
            for i, row in enumerate(retries):
                if (row["seed"] != seed or int(row["trial"]) != i // 3 + 1
                        or int(row["round"]) != i % 3 + 1):
                    raise ValueError(f"out of order recovery attempt in shard {shard}")
                event, target, point = row["event"], int(row["target"]), int(row["ordinal"])
                if not (0 < target <= 8 * (i % 3 + 1) and (
                        (event in BOUNDARIES and point == target)
                        or (event == "completed" and point < target))):
                    raise ValueError(f"bad recovery interruption in shard {shard}")
                cuts[event] += 1
        print("recovery events", dict(sorted(cuts.items())), file=sys.stderr)
    if args.acknowledged:
        if any(r["event"] != "completed" for r in rows):
            raise ValueError("a child died before the required acknowledgement")
    elif sum(r["event"] in BOUNDARIES for r in rows) < args.minimum:
        raise ValueError("too few confirmed operation boundaries")
    groups = defaultdict(list)
    for row in rows:
        groups["all", "all"].append(row)
        groups[row["mode"], "all"].append(row)
        groups["all", row["job"]].append(row)
        groups[row["mode"], row["job"]].append(row)

    writer = csv.writer(sys.stdout, lineterminator="\n")
    writer.writerow((
        "mode", "job", "kills", "boundary", "timer_unconfirmed", "completed", "worker",
        "journal", "reopened_twice", "historical_images", "old", "new", "unchanged",
        "attach_p50_ms", "attach_p99_ms", "attach_max_ms",
    ))
    for key in sorted(groups):
        writer.writerow([*key, *summarize(groups[key])])


if __name__ == "__main__":
    main()
