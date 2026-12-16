"""Check and summarize Strata and APFS mixed traces alongside the LayerFS Workspace probe."""

import argparse
import csv
import math
from collections import defaultdict
from pathlib import Path
from statistics import median


CASES = [(files, pairs) for files in (8, 64) for pairs in (128, 8192)]
LONG_CASES = [(8, 65536), (64, 65536)]
MODES = (("warm", "apfs"), ("warm", "sqlite"), ("warm", "log"),
         ("reopen", "sqlite"), ("reopen", "log"))
METRICS = ("front_pairs_s", "full_pairs_s", "flush_ms", "p50_us", "p99_us",
           "max_us", "host_reads", "host_read_bytes", "early_syncs", "total_syncs")
HEADERS = ("files", "pairs", "state", "mode", "n", *METRICS, "front_min", "front_max")


def summary(rows: list[dict]) -> tuple:
    """Aggregate each metric independently, preserving the worst observed pair latency."""
    rates = [row["front_pairs_s"] for row in rows]
    values = []
    for key in METRICS:
        samples = [row[key] for row in rows if key in row]
        values.append((max if key == "max_us" else median)(samples) if samples else "")
    return len(rows), *values, min(rates), max(rates)


def load_runs(paths: list[Path], cases: list[tuple] = CASES, spill: bool = False) -> dict:
    """Require complete rounds and check durations, percentiles and durability counters."""
    groups = defaultdict(list)
    expected = {(f, n, state, mode, trial) for f, n in cases for state, mode in MODES
                for trial in (1, 2, 3)}
    for path in paths:
        seen = set()
        with path.open() as stream:
            for row in csv.DictReader(stream):
                mode = "log" if row["mode"] == "buffered" else row["mode"]
                key = int(row["files"]), int(row["pairs"]), row["state"], mode
                sample = *key, int(row["trial"])
                if sample in seen or sample not in expected:
                    raise ValueError(f"unexpected sample {sample} in {path}")
                seen.add(sample)
                data = {name: float(row[name]) for name in METRICS}
                pressure = spill and mode != "apfs"
                if not (all(math.isfinite(v) and v >= 0 for v in data.values())
                        and data["p50_us"] <= data["p99_us"] <= data["max_us"]
                        and 0 < data["full_pairs_s"] <= data["front_pairs_s"]
                        and (data["early_syncs"] > 0) == pressure
                        and data["total_syncs"] > data["early_syncs"]):
                    raise ValueError(f"invalid measurement in {path} {row}")
                if mode == "apfs":
                    # The counters instrument Strata's container, not host pread.
                    del data["host_reads"], data["host_read_bytes"]
                groups[key].append(data)
        if seen != expected:
            raise ValueError(f"missing measurements in {path} {expected - seen}")
    return {key: summary(rows) for key, rows in groups.items()}


def load_layer(path: Path, rounds: int, cases: list[tuple] = CASES) -> dict:
    """Keep Workspace foreground timings separate from Strata's post-flush measurements."""
    trials = defaultdict(dict)
    names = {"mixed": "front_pairs_s", "p50": "p50_us", "p99": "p99_us", "max": "max_us"}
    with path.open() as stream:
        for row in csv.DictReader(stream):
            if row["probe"] != "layerfs-mixed":
                continue
            label, files, count = row["operation"].split("-")
            trial = int(files), int(count), int(row["group"]), int(row["trial"])
            key = names[label]
            value = float(row["rate"])
            if key in trials[trial] or not math.isfinite(value) or value <= 0:
                raise ValueError(f"invalid LayerFS sample {row}")
            trials[trial][key] = value
    groups = defaultdict(list)
    for files, count in cases:
        for group in range(1, rounds + 1):
            for number in (1, 2, 3):
                row = trials.pop((files, count, group, number))
                if not (row.keys() == set(names.values())
                        and row["p50_us"] <= row["p99_us"] <= row["max_us"]):
                    raise ValueError(f"invalid LayerFS measurement {row}")
                groups[files, count, "warm", "layerfs"].append(row)
    if trials:
        raise ValueError(f"unexpected LayerFS trials {trials.keys()}")
    return {key: summary(rows) for key, rows in groups.items()}


def main() -> None:
    """Generate foreground ratios only for equivalent states. Keep page trials separate."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path)
    args = parser.parse_args()
    root = args.directory
    runs = load_runs([root / f"mix{i}.csv" for i in (1, 2, 3)])
    layer = root / "layer-mixed.csv"
    runs.update(load_layer(layer if layer.exists() else root / "layer.csv", 3))
    cases = CASES
    if (root / "long.csv").exists() or (root / "layer-long.csv").exists():
        runs.update(load_runs([root / "long.csv"], LONG_CASES))
        runs.update(load_layer(root / "layer-long.csv", 1, LONG_CASES))
        cases = CASES + LONG_CASES
    before = load_runs([root / "before.csv"]) if (root / "before.csv").exists() else {}
    if (root / "long-before.csv").exists():
        before.update(load_runs([root / "long-before.csv"], LONG_CASES, spill=True))
    if (root / "spill.csv").exists():
        groups = load_runs([root / "spill.csv"], LONG_CASES, spill=True)
        with (root / "writeback.csv").open("w", newline="") as stream:
            writer = csv.writer(stream, lineterminator="\n")
            writer.writerow(("writeback_mib", *HEADERS))
            for key, row in sorted(groups.items()):
                if key[-1] != "apfs":
                    writer.writerow((128, *key, *runs[key]))
                    writer.writerow((4, *key, *row))
    with (root / "mixed.csv").open("w", newline="") as stream:
        writer = csv.writer(stream, lineterminator="\n")
        writer.writerow((*HEADERS, "over_layerfs", "over_apfs", "before_front_pairs_s",
                         "before_host_read_bytes", "over_before"))
        for files, count in cases:
            for state, mode in (("warm", "layerfs"), *MODES):
                key = files, count, state, mode
                row = runs[key]
                ratios = [round(row[1] / runs[files, count, state, base][1], 4)
                          if state == "warm" and mode in ("log", "sqlite") else ""
                          for base in ("layerfs", "apfs")]
                old = before.get(key) if mode in ("log", "sqlite") else None
                change = (old[1], old[1 + METRICS.index("host_read_bytes")],
                          round(row[1] / old[1], 4)) if old else ("", "", "")
                writer.writerow((*key, *row, *ratios, *change))
    if any(root.glob("sweep-*.csv")):
        with (root / "page-sweep.csv").open("w", newline="") as stream:
            writer = csv.writer(stream, lineterminator="\n")
            writer.writerow(("page_kib", *HEADERS))
            for size in (4, 8, 16, 32, 64):
                group = load_runs([root / f"sweep-{size}.csv"])
                for key, values in sorted(group.items()):
                    if key[-1] != "apfs":
                        writer.writerow((size, *key, *values))


if __name__ == "__main__":
    main()
