"""Replay straight chords on identical packed input and retain budget discrepancies."""

import argparse
import hashlib
import json
from pathlib import Path
import subprocess


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("native", "rust", "out"):
        parser.add_argument("--" + name, type=Path, required=True)
    parser.add_argument("--replay", type=Path, action="append", default=[])
    args = parser.parse_args()
    stream = subprocess.check_output([args.native, "--emit"])
    for binary in args.replay:
        if subprocess.check_output([binary, "--emit"]) != stream:
            raise ValueError(f"different packed meshes from {binary}")
    lines = subprocess.check_output([args.rust], input=stream).decode().splitlines()
    count, vertices, triangles, error, cases, open_count, different = lines.pop().split()
    rows = []
    for line in lines:
        label, limit, actual, reference, unpaired = line.split()
        if label != "budget" or int(limit) != 25 + len(rows):
            raise ValueError("incomplete budget sweep")
        rows.append(dict(limit=int(limit), native=int(actual), rust=int(reference),
                         rust_unpaired=int(unpaired)))
    if len(rows) != int(cases) or sum(row["rust_unpaired"] > 0 for row in rows) != int(open_count):
        raise ValueError("inconsistent counts")
    report = dict(cases=int(count), vertices=int(vertices), triangles=int(triangles),
                  normal_packing_error=float(error), replays=len(args.replay),
                  constrained_different=int(different), rust_unpaired_cases=int(open_count),
                  native_unpaired_cases=0, budgets=rows, sha256=hashlib.sha256(stream).hexdigest())
    args.out.write_text(json.dumps(report, sort_keys=True, indent=2) + "\n")
    print({k: v for k, v in report.items() if k != "budgets"})


if __name__ == "__main__":
    main()
