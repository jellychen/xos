"""Rotate independent array builds and report medians only for identical validated output."""

import argparse
import csv
import math
from pathlib import Path
import statistics
import subprocess


def measure(program, case):
    """Read the operator-only timer after the external geometry checks succeeded."""
    result = subprocess.check_output([program, case], text=True)
    row = result.strip().split(",")
    if len(row) != 6 or row[0] != case or int(row[3]) < 100000:
        raise ValueError(f"Incomplete array case from {program} on {case}")
    ms = float(row[-1])
    if not math.isfinite(ms) or ms <= 0:
        raise ValueError(f"Invalid timer from {program} on {case}")
    return row[1:5], ms


def main():
    """Require all builds and rounds to preserve every slot digest for each workload."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    parser.add_argument("builds", nargs="+", metavar="NAME=PROGRAM")
    parser.add_argument("--rounds", type=int, default=7)
    args = parser.parse_args()
    programs = {}
    for spec in args.builds:
        name, sep, path = spec.partition("=")
        if not sep or not name or not path or name in programs:
            parser.error("Give each executable a unique name")
        programs[name] = Path(path).resolve(strict=True)
    if args.rounds < 1:
        parser.error("Expected a positive number of rounds")
    records = []
    for case in ("plates", "row", "ring"):
        reference = None
        samples = {name: [] for name in programs}
        names = list(programs)
        for index in range(args.rounds):
            rotation = index % len(names)
            for name in names[rotation:] + names[:rotation]:
                state, ms = measure(programs[name], case)
                if reference is None:
                    reference = state
                elif reference != state:
                    raise ValueError(f"{case} mismatch in {name} on round {index + 1}")
                records.append([case, index + 1, name, *state, ms])
                samples[name].append(ms)
        for name, values in samples.items():
            print(case, name, statistics.median(values), flush=True)
    with args.output.open("w", newline="") as output:
        writer = csv.writer(output, lineterminator="\n")
        writer.writerow(["case", "round", "build", "vertices", "edges", "faces", "digest", "ms"])
        writer.writerows(records)


if __name__ == "__main__":
    main()
