"""Validate exported archives and compare automatic supports with the same inputs sliced without them."""

import argparse
from collections import Counter, defaultdict
import csv
import hashlib
import json
import math
from pathlib import Path
from zipfile import ZipFile


def rows(directory, expected):
    """Read one ordered manifest, checking support switches before comparing the results."""
    if (directory / "support-mode.txt").read_text().strip() != expected:
        raise ValueError(f"Expected {expected} mode in {directory}")
    with (directory / "manifest.csv").open(newline="") as source:
        yield from csv.DictReader(source)


def verify_entry(archive, name, digest):
    """Check both ZIP CRC and the externally stored SHA-256 digest."""
    data = archive.read(name)
    if hashlib.sha256(data).hexdigest() != digest:
        raise ValueError(f"Archive mismatch at {name}")


def summarize(auto, off, baseline=None):
    """Count per-family failures, support-only changes and baseline regressions."""
    totals = Counter()
    families = defaultdict(Counter)
    failures = Counter()
    examples = {}
    signatures = set()
    meshes = set()
    common = defaultdict(list)
    streams = [rows(auto, "auto"), rows(off, "off")]
    if baseline:
        streams.append(rows(baseline, "auto"))
    cases = enumerate(zip(*streams, strict=True))
    for group in range(10):
        with (ZipFile(auto / f"{group:02d}-stl.zip") as stls,
              ZipFile(auto / f"{group:02d}-gcode.zip") as jobs):
            exported = 0
            for _ in range(10000):
                number, (row, control, *prior) = next(cases)
                stem = f"{number:05d}-{row['family']}"
                for item in [row, control, *prior]:
                    if (number != int(item["id"]) or item["family"] != row["family"]
                            or row["stl_sha256"] != item["stl_sha256"]
                            or row["shape_sha256"] != item["shape_sha256"]):
                        raise ValueError(f"Unmatched input at {stem}")
                signatures.add(row["shape_sha256"])
                meshes.add(row["stl_sha256"])
                verify_entry(stls, stem + ".stl", row["stl_sha256"])
                ok = row["stage"] == "ok"
                disabled = control["stage"] == "ok"
                count = families[row["family"]]
                count["models"] += 1
                count["auto_exported"] += ok
                count["off_exported"] += disabled
                count["both_failed"] += not ok and not disabled
                count["only_auto_failed"] += not ok and disabled
                count["only_off_failed"] += ok and not disabled
                count["with_support"] += ok and float(row["support_mm3"]) > 0
                if disabled and (float(control["support_mm3"]) or int(control["contacts"])):
                    raise ValueError(f"Unexpected supports in diagnostic control at {stem}")
                expected = round(float(row["height_mm"]) / 0.2)
                if prior:
                    previous = prior[0]
                    was_ok = previous["stage"] == "ok"
                    count["baseline_exported"] += was_ok
                    count["baseline_extra_layer"] += int(previous["layers"]) > expected
                    count["recovered"] += ok and not was_ok
                    count["regressed"] += was_ok and not ok
                    if ok and was_ok:
                        for key in ("filament_mm", "estimated_s", "support_mm3"):
                            common["baseline_" + key].append(float(previous[key]))
                            common["current_" + key].append(float(row[key]))
                count["extra_layer"] += int(row["layers"]) > expected
                if ok:
                    exported += 1
                    verify_entry(jobs, stem + ".gcode", row["gcode_sha256"])
                    if (int(row["layers"]) != expected or int(row["deposited_layers"]) != expected
                            or int(row["unresolved_layers"]) or not float(row["filament_mm"]) > 0):
                        raise ValueError(f"Incomplete deposition at {stem}")
                    count["deposited_layers"] += expected
                else:
                    if row["gcode_sha256"] or int(row["gcode_bytes"]):
                        raise ValueError(f"Unexpected output at {stem}")
                    reason = row["family"], row["stage"], row["code"], row["message"]
                    failures[reason] += 1
                    examples.setdefault(reason, stem)
            if len(stls.infolist()) != 10000 or len(jobs.infolist()) != exported:
                raise ValueError(f"Unexpected members in group {group}")
    if next(cases, None) is not None or len(meshes) != 100000 or len(signatures) != 100000:
        raise ValueError("Expected 100000 distinct meshes and distance signatures")
    for family in families.values():
        totals.update(family)
    return {
        "unique_stl": len(meshes), "unique_distance_signatures": len(signatures),
        "common_exports": len(common.get("current_filament_mm", ())),
        "common_export_totals": {key: round(math.fsum(values), 5) for key, values in common.items()},
        "totals": totals, "families": dict(families),
        "failures": [dict(family=key[0], stage=key[1], code=int(key[2]), message=key[3],
                          count=n, example=examples[key]) for key, n in failures.most_common()],
    }


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("auto", type=Path)
    parser.add_argument("off", type=Path)
    parser.add_argument("--baseline", type=Path)
    args = parser.parse_args()
    print(json.dumps(summarize(args.auto, args.off, args.baseline), indent=2))
