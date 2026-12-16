"""Recompute Strata workspace medians from checked, alternating release traces."""

import argparse
import csv
import math
import statistics
from collections import defaultdict
from pathlib import Path

UNITS = {
    "create": 128, "stat": 4096, "readdir-128": 128, "rename": 128, "unlink": 128,
    "modify-1B": 128, "append-4K": 128, "seq-W MiB/s": 8, "seq-R MiB/s": 256,
    "rand-W 4K": 128, "rand-R 4K": 4096, "truncate": 128, "clear": 1, "reclaim": 1,
    "hot-read-file": 10000,
}


def rows(path, size, delimiter=","):
    """Reject incomplete samples and repeatable empty reports."""
    with path.open(newline="") as stream:
        group = list(csv.DictReader(stream, delimiter=delimiter))
    if len(group) != size:
        raise ValueError(f"{path} has {len(group)} rows, expected {size}")
    return group


def traces(folder, variant):
    """Collect each trial and the sum of all 15 measured operation durations."""
    values = defaultdict(list)
    for trial in range(1, 7):
        name = f"{variant}-{trial}.csv"
        elapsed = defaultdict(dict)
        for row in rows(folder / f"operations-{name}", 45):
            op = row["operation"]
            for key in ("native_full", "native_front", "strata_full", "strata_front"):
                rate = float(row[key])
                values[op, key].append(rate)
                elapsed[row["trial"], key][op] = 1000 * UNITS[op] / rate
        for (_, key), metrics in elapsed.items():
            if metrics.keys() != UNITS.keys():
                raise ValueError(metrics)
            values["trace-ms", key].append(sum(metrics.values()))
        for method, count in (("writes", 12), ("pairs", 24)):
            for row in rows(folder / f"{method}-{name}", count):
                if row["mode"] != "default":
                    raise ValueError(row)
                key = f"{method}-{row['files']}-{row[method]}"
                if method == "pairs":
                    key += "-" + row["state"]
                for label in ("through_flush_ops_s", "foreground_ops_s", "front_pairs_s",
                              "full_pairs_s", "p50_us", "p99_us", "max_us", "flush_ms",
                              "total_syncs", "host_read_bytes"):
                    if label in row:
                        values[key, label].append(float(row[label]))
        for row in rows(folder / f"versions-{name}", 21, " "):
            if row["mode"] != "journal":
                raise ValueError(row)
            for label in ("capture-us", "rollback-us", "first-write-us", "rollover-us"):
                values["versions-" + row["names"], label].append(float(row[label]))
    return values


def change(first, second):
    """Use numeric delta for rates and elapsed times, preserving their signs."""
    return round((second / first - 1) * 100, 3) if first else ""


def summarize(folder, history):
    """Keep the historical baseline separate from the paired current-build controls."""
    single, shared = (traces(folder, name) for name in ("single", "shared"))
    previous = traces(history, "auto")
    for layout, values in (("single", single), ("shared", shared)):
        for row in rows(folder / "parallel.csv", 48):
            if row["check"] != "pass":
                raise ValueError(row)
            if row["layout"] != ("separate" if layout == "single" else "shared"):
                continue
            key = f"parallel-{row['clients']}-{row['budget']}"
            for name in list(row)[4:-1]:
                values[key, name].append(float(row[name]))
        for dataset in ("long", "limited"):
            for row in rows(folder / f"{dataset}-{layout}.csv", 12):
                key = f"{dataset}-{row['files']}-{row['state']}"
                for label in ("front_pairs_s", "full_pairs_s", "flush_ms", "p99_us", "max_us",
                              "stalls_10ms", "p9999_us", "host_read_bytes"):
                    if label in row:
                        values[key, label].append(float(row[label]))
    if single.keys() != shared.keys():
        raise ValueError("missing scenario")
    with (folder / "summary.csv").open("w", newline="") as stream:
        out = csv.writer(stream, lineterminator="\n")
        out.writerow(("trace", "metric", "samples", "previous", "single", "shared",
                      "single_vs_previous_pct", "shared_vs_single_pct", "shared_vs_previous_pct",
                      "single_min", "single_max", "shared_min", "shared_max"))
        for key, data in single.items():
            expected = (42 if key[0].startswith("versions-") else
                        6 if key[0].startswith("parallel-") else
                        3 if key[0].startswith(("long-", "limited-")) else 18)
            if len(data) != expected or len(shared[key]) != expected:
                raise ValueError((key, expected, len(data), len(shared[key])))
            left, right = statistics.median(data), statistics.median(shared[key])
            old = statistics.median(previous[key]) if key in previous else None
            if old is not None and len(previous[key]) != expected:
                raise ValueError(key)
            out.writerow((*key, expected, round(old, 5) if old is not None else "",
                          round(left, 5), round(right, 5), change(old, left), change(left, right),
                          change(old, right), min(data), max(data), min(shared[key]), max(shared[key])))


def compare_hosts(folder, layer, long_layer):
    """Match native, direct Strata and LayerFS foreground work without inventing barriers."""
    grouped = defaultdict(list)
    for path in (layer, long_layer):
        with path.open(newline="") as source:
            for row in csv.DictReader(source):
                if row["probe"] in ("layerfs-vfs", "layerfs-multi", "layerfs-mixed"):
                    grouped[row["operation"], "layer_front"].append(float(row["rate"]))

    for trial in range(1, 7):
        for layout in ("single", "shared"):
            for row in rows(folder / f"operations-{layout}-{trial}.csv", 45):
                key = row["operation"].split()[0]
                for side in ("front", "full"):
                    grouped[key, f"{layout}_{side}"].append(float(row[f"strata_{side}"]))
                    if layout == "shared":
                        grouped[key, f"native_{side}"].append(float(row[f"native_{side}"]))
        for layout in ("native", "single", "shared"):
            suite = [(f"matched-{layout}-{trial}", 12), (f"pairs-{layout}-{trial}", 24)]
            if trial == 1:
                suite.append((f"long-{layout}", 12))
            for filename, length in suite:
                for row in rows(folder / f"{filename}.csv", length):
                    if row.get("state", "warm") != "warm":
                        continue
                    if row["mode"] not in (("apfs", "native") if layout == "native" else ("default",)):
                        raise ValueError(row)
                    if "writes" in row:
                        op = f"multi-{row['files']}-{row['writes']}"
                        front, full = "foreground_ops_s", "through_flush_ops_s"
                    else:
                        op = f"mixed-{row['files']}-{row['pairs']}"
                        front, full = "front_pairs_s", "full_pairs_s"
                    grouped[op, layout + "_front"].append(float(row[front]))
                    grouped[op, layout + "_full"].append(float(row[full]))

    with (folder / "hosts.csv").open("w", newline="") as target:
        out = csv.writer(target, lineterminator="\n")
        columns = ("native_front", "single_front", "shared_front", "layer_front",
                   "native_full", "single_full", "shared_full")
        out.writerow(("operation", "samples", *columns, "front_vs_layer", "full_vs_native"))
        names = [key.split()[0] for key in UNITS if key not in ("reclaim", "hot-read-file")]
        names.extend(f"multi-{n}-{k}" for n in (1, 8) for k in (128, 8192))
        names.extend(f"mixed-{n}-{k}" for n in (8, 64) for k in (128, 8192, 65536))
        for name in names:
            values = {}
            expected = 3 if name.endswith("-65536") else 18
            for column in columns:
                data = grouped[name, column]
                if len(data) != expected or not all(math.isfinite(x) and x > 0 for x in data):
                    raise ValueError((name, column, data))
                values[column] = statistics.median(data)
            out.writerow((name, expected, *(round(v, 5) for v in values.values()),
                          round(values["shared_front"] / values["layer_front"], 5),
                          round(values["shared_full"] / values["native_full"], 5)))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path)
    parser.add_argument("history", type=Path)
    parser.add_argument("--layer", type=Path, nargs=2, metavar=("VFS", "LONG"),
                        help="Include six groups of VFS, multi and mixed plus one long group")
    args = parser.parse_args()
    summarize(args.folder, args.history)
    if args.layer:
        compare_hosts(args.folder, *args.layer)
