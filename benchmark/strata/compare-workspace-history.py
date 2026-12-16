"""Compare the 39 published operations and six branch calls against both current layouts."""

import argparse
from collections import defaultdict
import csv
import io
import math
from pathlib import Path
import runpy
import statistics
import tarfile

HERE = Path(__file__).resolve().parent
PREVIOUS = HERE / "results" / "20261215-packed"
DEFAULTS = runpy.run_path(str(HERE / "compare-defaults.py"))
PROBE = DEFAULTS["REFERENCE"]
LAYOUTS = ("single", "shared")
BRANCHES = ("fork", "get", "list", "merge", "publish", "remove")


def records(path):
    """Load a standalone output without losing trial labels."""
    with path.open(newline="") as stream:
        return list(csv.DictReader(stream))


def earlier():
    """Use the exact release archive which produced the published table."""
    with tarfile.open(PREVIOUS / "release-trials.tar.gz", "r:gz") as bundle:
        before = bundle.extractfile("verified/comparison.csv").read()
        if before != (PREVIOUS / "latest.csv").read_bytes():
            raise ValueError("published file and verified archive do not match")
        branches = bundle.extractfile("verified/branch-comparison.csv").read()
    old = list(csv.DictReader(io.StringIO(before.decode())))
    calls = list(csv.DictReader(io.StringIO(branches.decode())))
    if len(set((r["suite"], r["operation"]) for r in old)) != 39:
        raise ValueError("expected all 39 historical operations")
    if [r["operation"] for r in calls] != list(BRANCHES):
        raise ValueError("unexpected historical branch operations")
    return old, calls


def checked(group, size):
    """Reject truncated outputs, invalid rates, missing comparisons and failed samples."""
    if len(group) != size or any(not math.isfinite(x) or x <= 0 for x in group):
        raise ValueError((size, group))
    return statistics.median(group)


def changes(reference, single, shared):
    """Keep the original rates along with all three percentage differences."""
    return (reference, single, shared, (single / reference - 1) * 100,
            (shared / reference - 1) * 100, (shared / single - 1) * 100)


def rounded(values):
    """Preserve extra digits for small deltas in the downloadable CSV."""
    return [round(value, 5) for value in values]


def metrics(root):
    """Load both execution orders of the longer probes and each checked host comparison."""
    extras, branches = defaultdict(list), defaultdict(list)
    for layout in LAYOUTS:
        for number in (1, 2):
            name = f"{layout}-{number}"
            measured = defaultdict(list)
            PROBE["read_strata"](root, name, "", measured)
            for (suite, op, method, side), data in measured.items():
                key = "native" if method == "apfs" else layout
                if method != "apfs" or layout == "shared":
                    checked(data, 3)
                    extras[suite, op, key, side].extend(data)
            for row in records(root / name / "branches.txt"):
                branches[layout, row["operation"]].append(float(row["ops_s"]))
    for row in records(root / "branches-layer.csv"):
        branches["layer", row["operation"]].append(float(row["rate"]))
    hosts = {r["operation"]: r for r in records(root / "hosts.csv")}
    if len(hosts) != 23:
        raise ValueError("incomplete native comparison")
    return hosts, extras, branches


def report(root):
    """Write front and full columns separately, without a fictitious LayerFS Flush."""
    history, previous_calls = earlier()
    hosts, extras, branches = metrics(root)
    refs = [DEFAULTS["layer"](root / label) for label in DEFAULTS["LAYERS"]]
    with (root / "operations.csv").open("w", newline="") as stream:
        writer = csv.writer(stream, lineterminator="\n")
        columns = ["suite", "operation", "unit", "samples"]
        for side in ("front", "full"):
            columns.extend(f"{name}_{side}" for name in (
                "previous", "single", "shared", "single_vs_old_pct", "shared_vs_old_pct",
                "shared_vs_single_pct", "native"))
        columns.extend(("layerfs_front", "layerfs_128_front", "front_vs_layer",
                        "front_vs_layer_128", "full_vs_native"))
        writer.writerow(columns)
        for old in history:
            suite, op = old["suite"], old["operation"]
            is_short = suite in ("8MiB", "multi", "mixed")
            samples = int(hosts[op]["samples"]) if is_short else 6
            rates = []
            for side in ("front", "full"):
                def current(variant):
                    if is_short:
                        return float(hosts[op][variant + "_" + side])
                    return checked(extras[suite, op, variant, side], samples)

                rates.append((*changes(float(old["strata_" + side]), current("single"),
                                        current("shared")), current("native")))
            layer, equal = [checked(ref[suite, op, "layerfs", "front"], 3) for ref in refs]
            front, full = rates
            row = (*front, *full, layer, equal, front[2] / layer, front[2] / equal,
                   full[2] / full[-1])
            writer.writerow((suite, op, old["unit"], samples, *rounded(row)))

    with (root / "branches.csv").open("w", newline="") as stream:
        writer = csv.writer(stream, lineterminator="\n")
        writer.writerow(("operation", "previous", "single", "shared", "single_vs_old_pct",
                         "shared_vs_old_pct", "shared_vs_single_pct", "layerfs",
                         "vs_layerfs", "shared_min", "shared_max"))
        for old in previous_calls:
            op = old["operation"]
            single, shared = [checked(branches[layout, op], 6) for layout in LAYOUTS]
            layer = checked(branches["layer", op], 3)
            values = (*changes(float(old["strata_ops"]), single, shared), layer, shared / layer,
                      min(branches["shared", op]), max(branches["shared", op]))
            writer.writerow((op, *rounded(values)))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path)
    report(parser.parse_args().folder)
