"""Compare matching Strata and LayerFS in-process workloads with the per-operation target."""

import argparse
import csv
import math
import statistics
import sys
from collections import defaultdict
from pathlib import Path


def checked_median(values: list[float]) -> float:
    """Require three positive trials or group medians for every reported workload."""
    if len(values) != 3 or not all(math.isfinite(v) and v > 0 for v in values):
        raise ValueError(f"expected three positive samples, got {values}")
    return statistics.median(values)


def references(directory: Path) -> dict[tuple[str, str], float]:
    """Use the same median-of-three grouping as compare-layerfs.py."""
    trials = defaultdict(dict)
    with (directory / "layer.csv").open(encoding="utf-8", newline="") as source:
        for row in csv.DictReader(source):
            key = (row["probe"], row["operation"], int(row["group"]))
            trial = int(row["trial"])
            if trial not in (1, 2, 3) or trial in trials[key]:
                raise ValueError(f"invalid or duplicate trial for {key}")
            trials[key][trial] = float(row["rate"])
    rates = defaultdict(list)
    for (probe, operation, _), values in trials.items():
        rates[probe, operation].append(checked_median(list(values.values())))
    result = {}
    for key, medians in rates.items():
        if key[0] == "layerfs-bulk" and len(medians) == 1:
            result[key] = medians[0]
        elif key[0] == "layerfs-vfs":
            result[key] = checked_median(medians)
    stress = (directory / "parallel.txt").read_text().splitlines()
    result["stress", "pair"] = checked_median(
        [float(row.split()[5]) for row in stress if row.startswith("stress layerfs ")]
    )
    return result


def measured(directory: Path) -> dict[tuple[str, str], float]:
    """Use ordinary writes including the final logical flush, never the fastest available API."""
    samples = defaultdict(list)
    for line in (directory / "buffer.txt").read_text().splitlines():
        if "median" not in line:
            samples["8MiB", line.split()[0]].append(float(line[18:].split()[1]))
    for line in (directory / "bulk.txt").read_text().splitlines():
        _, mode, _, operation, rate = line.split()
        if mode == "strata":
            samples["256MiB", operation].append(float(rate))
    for line in (directory / "resize.txt").read_text().splitlines():
        _, mode, operation, steps, _, committed, *_ = line.split()
        if mode == "grouped":
            samples["resize", operation].append(float(steps) * 1e6 / float(committed))
    for line in (directory / "edit.txt").read_text().splitlines():
        _, mode, count, size, _, committed, *_ = line.split()
        if mode == "buffered" and size != "65536":
            samples["edit", f"edit-{count}-{size}"].append(float(committed))
    for line in (directory / "parallel.txt").read_text().splitlines():
        if line.startswith("stress strata-buffered "):
            samples["stress", "pair"].append(float(line.split()[5]))
    return {key: checked_median(rates) for key, rates in samples.items()}


def main() -> None:
    """Print the complete comparison and optionally require every matched row to pass."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path, help="directory of recorded samples")
    parser.add_argument("--require-3x", action="store_true", help="exit 1 if any target is missed")
    args = parser.parse_args()
    baseline = references(args.directory)
    tested = measured(args.directory)
    writer = csv.writer(sys.stdout, lineterminator="\n")
    writer.writerow(("suite", "operation", "unit", "strata", "layerfs", "ratio", "meets_3x"))
    covered = set()
    passed = 0
    for (suite, op), value in tested.items():
        if suite == "8MiB" and op in ("reclaim", "hot-read-file"):
            continue
        family = {"256MiB": "layerfs-bulk", "stress": "stress"}.get(suite, "layerfs-vfs")
        key = (family, op)
        reference = baseline[key]
        covered.add(key)
        unit = "MiB/s" if op in ("seq-W", "seq-R", "scan-after") else "ops/s"
        if suite == "stress":
            unit = "pairs/s"
        ratio = value / reference
        passed += ratio >= 3
        writer.writerow((suite, op, unit, f"{value:.3f}", f"{reference:.3f}", f"{ratio:.5f}", int(ratio >= 3)))
    if len(covered) != 29 or covered != baseline.keys():
        raise ValueError(f"incomplete comparison, unmatched rows {set(baseline) ^ covered}")
    print(f"{passed}/{len(covered)} matched workloads reached 3x", file=sys.stderr)
    if args.require_3x and passed != len(covered):
        sys.exit(1)


if __name__ == "__main__":
    main()
