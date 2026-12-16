"""Compare stock Strata and upstream LayerFS VFS trials with a second cache control."""

import argparse
import csv
import math
import runpy
from collections import defaultdict
from pathlib import Path
from statistics import median


REFERENCE = runpy.run_path(str(Path(__file__).with_name("compare-performance.py")))
LAYERS = ("layer-default", "layer-128")
MIXED = tuple(f"mixed-{files}-{count}" for files in (8, 64) for count in (128, 8192, 65536))


def trials(values: dict, *key) -> list:
    """Reject missing, duplicate-sized, non-finite and non-positive rate groups."""
    group = values[key]
    if len(group) != 3 or not all(math.isfinite(x) and x > 0 for x in group):
        raise ValueError(f"expected three positive measurements for {key}, got {group}")
    return group


def layer(root: Path) -> dict:
    """Collect VFS foreground rates only. These probes have no equivalent flush sample."""
    values = defaultdict(list)
    REFERENCE["read_layer"](root, values)
    for name in ("layer.csv", "long.csv"):
        with (root / name).open() as stream:
            for row in csv.DictReader(stream):
                if row["probe"] in ("layerfs-multi", "layerfs-mixed"):
                    suite = row["probe"].removeprefix("layerfs-")
                    values[suite, row["operation"], "layerfs", "front"].append(float(row["rate"]))
    return values


def strata(root: Path, policy: str) -> dict:
    """Both runs used the default timer profile. Only the per-request run enables WAL."""
    values = defaultdict(list)
    REFERENCE["read_strata"](root, policy, "", values)
    seen = set()
    for name in ("multi", "mixed", "long"):
        with (root / policy / f"{name}.csv").open() as stream:
            for row in csv.DictReader(stream):
                if row["mode"] != "default":
                    raise ValueError(f"wrong Strata mode in {name}")
                if name == "multi":
                    op = f"multi-{row['files']}-{row['writes']}"
                    suite, before, after = "multi", "foreground_ops_s", "through_flush_ops_s"
                else:
                    op = f"mixed-{row['files']}-{row['pairs']}"
                    suite = {"warm": "mixed", "reopen": "reopen"}[row["state"]]
                    before, after = "front_pairs_s", "full_pairs_s"
                    for field in ("p50_us", "p99_us", "max_us"):
                        values[suite, op, policy, field].append(float(row[field]))
                key = suite, op, int(row["trial"])
                if key in seen or key[-1] not in (1, 2, 3):
                    raise ValueError(f"invalid trial {key} in {policy}")
                seen.add(key)
                values[suite, op, policy, "front"].append(float(row[before]))
                values[suite, op, policy, "full"].append(float(row[after]))
                values[suite, op, policy, "flush_ms"].append(float(row["flush_ms"]))
    return values


def report(root: Path, *, include_wal=True) -> None:
    """Use ratios of medians, never an average of unlike workloads."""
    values = strata(root, "default")
    wal = strata(root, "per-request") if include_wal else None
    layers = [layer(root / tag) for tag in LAYERS]
    with (root / "comparison.csv").open("w", newline="") as stream:
        writer = csv.writer(stream, lineterminator="\n")
        writer.writerow(("suite", "operation", "unit", "strata_front", "strata_full",
                         "layerfs", "ratio", "layerfs_128", "ratio_128", "wal_front", "wal_full"))
        for suite, operations in {**REFERENCE["WORKLOADS"], "mixed": MIXED}.items():
            for op in operations:
                unit = "MiB/s" if op in ("seq-W", "seq-R", "scan-after") else "ops/s"
                if suite in ("mixed", "stress"):
                    unit = "pairs/s"
                front = median(trials(values, suite, op, "default", "front"))
                full = median(trials(values, suite, op, "default", "full"))
                row = [suite, op, unit, round(front, 3), round(full, 3)]
                for other in layers:
                    rate = median(trials(other, suite, op, "layerfs", "front"))
                    row.extend((round(rate, 3), round(front / rate, 6)))
                for boundary in ("front", "full"):
                    row.append(round(median(trials(wal, suite, op, "per-request", boundary)), 3)
                               if wal is not None else "")
                writer.writerow(row)

    with (root / "latency.csv").open("w", newline="") as stream:
        writer = csv.writer(stream, lineterminator="\n")
        writer.writerow(("operation", "mode", "p50_us", "p99_us", "worst_us", "flush_ms"))
        for op in MIXED:
            for suite in ("mixed", "reopen"):
                row = [median(trials(values, suite, op, "default", key))
                       for key in ("p50_us", "p99_us")]
                worst = max(trials(values, suite, op, "default", "max_us"))
                flush = median(trials(values, suite, op, "default", "flush_ms"))
                writer.writerow((op, "warm" if suite == "mixed" else suite, *row, worst, flush))
            for name, other in zip(LAYERS, layers):
                row = []
                for key in ("p50", "p99", "max"):
                    metric = op.replace("mixed", key)
                    group = trials(other, "mixed", metric, "layerfs", "front")
                    row.append(max(group) if key == "max" else median(group))
                writer.writerow((op, name, *row, ""))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path)
    report(parser.parse_args().directory)
