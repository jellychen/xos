"""Time identical retained-body queries only after confirming matching answers."""

import argparse
import csv
import os
from pathlib import Path
from statistics import median
import subprocess


def sample(binary, count, cases):
    data = "".join(row["input"]+"\n" for row in cases)
    measured = subprocess.run([str(binary)], env=dict(os.environ, TS_CONTACT_REPEAT=str(count)),
                              input=data, capture_output=True, text=True, check=True, timeout=120)
    times = [int(t)/count for t in measured.stderr.splitlines()]
    if len(times) != len(cases) or min(times) <= 0:
        raise ValueError((binary, times))
    for row, result in zip(cases, measured.stdout.splitlines(), strict=True):
        fev = row["native_fev"].replace("/", " ")
        if result != f"yes 100000 0 0 {fev}":
            raise ValueError((binary, row["id"], result))
    return times


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--native", required=True, type=Path)
    parser.add_argument("--local", required=True, type=Path)
    parser.add_argument("--rounds", default=5, type=int)
    args = parser.parse_args()
    with Path(__file__).with_name("contact-round.csv").open(newline="") as stream:
        rows = list(csv.DictReader(stream))
    # Both orders of clearance, flush fit, end contact, sleeve fit, wall contact and enclosed box.
    cases = [rows[i+j] for i in (0, 2, 8, 12, 16, 20) for j in (0, 1)]
    for row in cases:
        if not (row["expected"] == row["local"] == row["native"] == "yes"):
            raise ValueError(row)
    runs = {"native": [], "local": []}
    for i in range(args.rounds):
        order = ["native", "local"] if i % 2 == 0 else ["local", "native"]
        for name in order:
            count = 5 if name == "native" else 10000
            runs[name].append(sample(getattr(args, name).resolve(), count, cases))
    print("id,scenario,native_median_ns,local_median_ns")
    for j, row in enumerate(cases):
        values = [median(sample[j] for sample in group) for group in runs.values()]
        print(row["id"], row["scenario"], *values, sep=",")


if __name__ == "__main__":
    main()
