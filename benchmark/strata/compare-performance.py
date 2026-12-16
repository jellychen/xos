"""Summarize verified Strata, host and LayerFS trials without inferring missing barriers."""

import argparse
import csv
import math
import statistics
from collections import defaultdict
from pathlib import Path


BACKENDS = ("sqlite", "log", "wal")
READS = {"stat", "readdir-128", "seq-R", "rand-R", "rand-after", "scan-after", "hot-read-file"}
WORKLOADS = {
    "8MiB": ("create", "stat", "readdir-128", "rename", "unlink", "modify-1B", "append-4K",
             "seq-W", "seq-R", "rand-W", "rand-R", "truncate", "clear"),
    "256MiB": ("seq-W", "seq-R", "rand-R", "rand-W", "rand-after", "scan-after"),
    "edit": ("edit-128-4096", "edit-8192-4096", "edit-128-1", "edit-8192-1"),
    "resize": ("shrink-4k", "shrink-half", "shrink-unaligned", "shrink-128", "zero"),
    "stress": ("pair",),
    "multi": ("multi-1-128", "multi-1-8192", "multi-8-128", "multi-8-8192"),
}


def samples(path: Path) -> list[list[str]]:
    """Read each text record, leaving the original trials intact."""
    return [line.split() for line in path.read_text().splitlines() if line.strip()]


def read_strata(root: Path, backend: str, suffix: str, values: dict) -> None:
    """Pair the same write loop before and after the explicit durability request."""
    directory = root / backend

    def put(suite, op, native, front, full):
        mode = "apfs" if native else backend
        values[suite, op, mode, "front"].append(float(front))
        values[suite, op, mode, "full"].append(float(full))

    with (directory / f"perf{suffix}.txt").open() as stream:
        for row in csv.DictReader(stream):
            op = row["operation"].split()[0]
            for name in ("native", "strata"):
                put("8MiB", op, name == "native", row[name + "_front"], row[name + "_full"])

    staging = {}
    for kind, mode, trial, op, rate in samples(directory / f"bulk{suffix}.txt"):
        key = mode, trial, op
        if kind == "front":
            staging[key] = rate
        elif kind == "bulk":
            before = rate if op in READS else staging.pop(key)
            put("256MiB", op, mode == "apfs-sync", before, rate)
        else:
            raise ValueError(f"unrecognized transfer record {kind}")
    if staging:
        raise ValueError(f"missing barrier results for {staging.keys()}")

    for row in samples(directory / f"edit{suffix}.txt")[1:]:
        _, mode, count, size, front, full, _, _ = row
        if size != "65536":
            put("edit", f"edit-{count}-{size}", mode == "native", front, full)

    for row in samples(directory / f"resize{suffix}.txt"):
        _, mode, op, steps, front, full, *_ = row
        if mode in ("journal", "native-sync"):
            units = int(steps) * 1e6
            put("resize", op, mode == "native-sync", units / float(front), units / float(full))

    if suffix:
        return
    for row in samples(directory / "stress.txt"):
        kind, mode, trial = row[:3]
        if mode == "versions":
            continue
        if kind == "front":
            staging[mode, trial] = row[3]
        else:
            put("stress", "pair", mode == "native", staging.pop((mode, trial)), row[5])
    if staging:
        raise ValueError(f"incomplete concurrent trials for {backend}")


def read_layer(root: Path, values: dict) -> None:
    """Use matching Workspace operations. Keep the separate JSON SDK out of the VFS table."""
    with (root / "layer.csv").open() as stream:
        for row in csv.DictReader(stream):
            if row["probe"] not in ("layerfs-vfs", "layerfs-bulk"):
                continue
            op = row["operation"]
            suite = "256MiB" if row["probe"] == "layerfs-bulk" else "8MiB"
            if op in WORKLOADS["edit"]:
                suite = "edit"
            if op in WORKLOADS["resize"]:
                suite = "resize"
            values[suite, op, "layerfs", "front"].append(float(row["rate"]))
    for row in samples(root / "layer-stress.txt"):
        if row[:2] == ["stress", "layerfs"]:
            values["stress", "pair", "layerfs", "front"].append(float(row[5]))


def read_multi(root: Path, values: dict) -> None:
    """Check all file counts and trial IDs before aggregating alternating writes."""
    seen = set()

    def record(mode, op, trial, front, full=None):
        key = mode, op, trial
        if trial not in (1, 2, 3) or op not in WORKLOADS["multi"] or key in seen:
            raise ValueError(f"invalid alternating write trial {key}")
        seen.add(key)
        values["multi", op, mode, "front"].append(float(front))
        if full is not None:
            values["multi", op, mode, "full"].append(float(full))

    modes = {"apfs": "apfs", "buffered": "log", "wal": "wal", "sqlite": "sqlite"}
    with (root / "multi.csv").open() as stream:
        for row in csv.DictReader(stream):
            op = f"multi-{row['files']}-{row['writes']}"
            record(modes[row["mode"]], op, int(row["trial"]),
                   row["foreground_ops_s"], row["through_flush_ops_s"])

    external = root / "layer-multi.csv"
    with (external if external.exists() else root / "layer.csv").open() as stream:
        for row in csv.DictReader(stream):
            if row["probe"] == "layerfs-multi":
                record("layerfs", row["operation"], int(row["trial"]), row["rate"])


def report(root: Path, values: dict) -> None:
    """Require the complete matrix. Aggregate raw trials, never average unlike workloads."""
    with (root / "comparison.csv").open("w", newline="") as stream, (
        root / "spread.csv"
    ).open("w", newline="") as spread:
        table = csv.writer(stream, lineterminator="\n")
        limits = csv.writer(spread, lineterminator="\n")
        modes = ("apfs", "layerfs", *BACKENDS)
        table.writerow(("suite", "operation", "unit", "boundary", *modes,
                        "log_over_apfs", "log_over_layerfs"))
        limits.writerow(("suite", "operation", "boundary", "backend", "n", "min", "median", "max"))
        for suite, operations in WORKLOADS.items():
            for op in operations:
                unit = "MiB/s" if op in ("seq-W", "seq-R", "scan-after") else "ops/s"
                if suite == "stress":
                    unit = "pairs/s"
                for boundary in (("read",) if op in READS else ("front", "full")):
                    rates = {}
                    for mode in modes:
                        if mode == "layerfs" and boundary == "full":
                            continue
                        key = suite, op, mode, "front" if boundary == "read" else boundary
                        group = values[key]
                        short = suite in ("stress", "multi") or (
                            suite == "256MiB" and mode == "layerfs"
                        )
                        count = 3 if short else 9
                        if mode == "apfs" and suite != "multi":
                            count *= len(BACKENDS)
                        if len(group) != count or not all(math.isfinite(x) and x > 0 for x in group):
                            raise ValueError(f"expected {count} valid rates for {key}, got {group}")
                        rates[mode] = statistics.median(group)
                        limits.writerow((suite, op, boundary, mode, count, min(group),
                                         rates[mode], max(group)))
                    layer = rates.get("layerfs")
                    table.writerow((suite, op, unit, boundary,
                                    *(round(rates[k], 3) if k in rates else "" for k in modes),
                                    round(rates["log"] / rates["apfs"], 6),
                                    round(rates["log"] / layer, 6) if layer else ""))


def main() -> None:
    """Take a directory containing three independently recorded rounds and the LayerFS traces."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path)
    args = parser.parse_args()
    values = defaultdict(list)
    read_layer(args.directory, values)
    read_multi(args.directory, values)
    for backend in BACKENDS:
        for suffix in ("", "-2", "-3"):
            read_strata(args.directory, backend, suffix, values)
    report(args.directory, values)


if __name__ == "__main__":
    main()
