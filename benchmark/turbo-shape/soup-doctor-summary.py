"""Summarize complete repair batches by family without excluding failures from counts."""

import argparse
import csv
import sys
from collections import Counter
from pathlib import Path


def load(path):
    """Reject truncated batches, duplicate inputs and unknown audit outcomes."""
    with path.open(encoding="utf-8") as stream:
        rows = list(csv.DictReader(stream))
    if not rows or len({row["seed"] for row in rows}) != len(rows):
        raise ValueError(f"missing or duplicate samples in {path}")
    for row in rows:
        if row["status"] not in {"invalid", "clean", "deviated", "rejected", "failed"}:
            raise ValueError(f"invalid audit in {path} at {row['seed']}")
    return rows


def summary(batch, family, rows, features=False):
    """Record geometric maxima only for measured outputs, along with their worst case ids."""
    counts = Counter(row["status"] for row in rows)
    faces = [int(row["faces"]) for row in rows]
    result = [batch, family, len(rows), min(faces), max(faces), sum(faces)]
    result.extend(counts[key] for key in ("clean", "deviated", "rejected", "invalid", "failed"))
    for key in ("lost", "added", "shape", "volume"):
        measured = [(float(row[key]), int(row["seed"])) for row in rows if row[key]]
        result.extend(max(measured, default=("", "")))
    if features:
        measured = [row for row in rows if row.get("feature_error")]
        worst = max(((float(row["feature_error"]), int(row["seed"])) for row in measured),
                    default=("", ""))
        masked = sum(float(row["shape"]) <= 1e-5 and float(row["volume"]) <= 1e-5
                     and float(row["feature_error"]) > 1e-4 for row in measured)
        result.extend((*worst, masked if measured else ""))
    return result


def main():
    """Combine any number of named CSV files, preserving separate batches and family totals."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--features", action="store_true",
                        help="Include local errors and split fixtures by surviving evidence")
    parser.add_argument("tables", nargs="+", help="One name=path.csv per complete batch")
    args = parser.parse_args()
    writer = csv.writer(sys.stdout, lineterminator="\n")
    header = ["batch", "family", "cases", "min_faces", "max_faces", "input_faces",
              "clean", "deviated", "rejected", "invalid", "failed", "max_lost",
              "lost_seed", "max_added", "added_seed", "max_shape", "shape_seed",
              "max_volume", "volume_seed"]
    if args.features:
        header.extend(("max_feature_error", "feature_seed", "masked"))
    writer.writerow(header)
    for table in args.tables:
        name, location = table.split("=", 1)
        rows = load(Path(location))
        writer.writerow(summary(name, "all", rows, args.features))
        if args.features and "feature_error" in rows[0]:
            for hidden, label in ((False, "visible-profile"), (True, "missing-peak")):
                subset = [row for row in rows if row["family"].startswith("hidden-") == hidden]
                if subset:
                    writer.writerow(summary(name, label, subset, True))
        for family in sorted({row["family"] or "unclassified" for row in rows}):
            group = [row for row in rows if (row["family"] or "unclassified") == family]
            writer.writerow(summary(name, family, group, args.features))


if __name__ == "__main__":
    main()
