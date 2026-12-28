"""Compare transverse midpoints at fixed z on monotone split sweeps with matching rails."""

import argparse
import csv
import math
from pathlib import Path
import subprocess


def sample(driver, batch):
    """Require both bands and independently check the height of every reported point."""
    text = "".join(row["input"] + "\n" for row in batch)
    result = subprocess.check_output([driver, "--midline"], input=text, text=True, timeout=180)
    for row, line in zip(batch, result.splitlines(), strict=True):
        header, first, second = line.split(" midline ")
        if header.split()[:2] != [row["id"], "ok"]:
            raise ValueError(("missing solid", row["id"]))
        strips = []
        for data, low, high in ((first, 0, 6), (second, 6, 20)):
            values = list(map(float, data.split()))
            if len(values) != 3 * 1023 or not all(map(math.isfinite, values)):
                raise ValueError(("bad midline", row["id"]))
            points = list(zip(*[iter(values)] * 3, strict=True))
            for i, (_, _, z) in enumerate(points, 1):
                if abs(z - (low + (high-low)*i/1024)) > 1.e-10:
                    raise ValueError(("bad height", row["id"], i))
            strips.append(points)
        yield strips


def compare(args):
    with args.sweeps.open(newline="") as stream:
        cases = [r for r in csv.DictReader(stream) if r["native"] == "ok"
                 and max(float(r["rail"]), float(r["native_join"])) <= 1.e-7
                 and max(float(r["first"]), float(r["second"])) > 1.e-7]
    if len(cases) != 38 or any(float(r[key]) for r in cases for key in ("local_back", "native_back")):
        raise ValueError("Review interior cases before using monotone inversion")
    rows = []
    for start in range(0, len(cases), 10):
        batch = cases[start:start+10]
        for case, local, native in zip(batch, sample(args.local, batch),
                                       sample(args.smlib, batch), strict=True):
            row = {"id": int(case["id"])}
            for name, a, b in zip(("first", "second"), local, native, strict=True):
                error, index = max((math.dist(p, q), i)
                                   for i, (p, q) in enumerate(zip(a, b, strict=True), 1))
                row[name] = error
                row[name + "_index"] = index
            rows.append(row)
    with args.output.open("w", newline="") as stream:
        writer = csv.DictWriter(stream, fieldnames=list(rows[0]), lineterminator="\n")
        writer.writeheader()
        writer.writerows(rows)
    for key in ("first", "second"):
        print(key, max(rows, key=lambda r: r[key]))
    print("both within 1e-7", sum(max(r["first"], r["second"]) <= 1.e-7 for r in rows))
    print("228", next(r for r in rows if r["id"] == 228))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("local", "smlib", "sweeps", "output"):
        parser.add_argument(name, type=Path)
    compare(parser.parse_args())
