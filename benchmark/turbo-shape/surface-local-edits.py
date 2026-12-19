"""Compare two Release kernels with the same checked local-edit workload."""

import argparse
import csv
import io
from pathlib import Path
import statistics
import subprocess

EDITS = ("FaceOps.Delete.1", "EdgeOps.Delete.1", "VertexOps.Delete.1",
         "EdgeOps.Dissolve.2", "FaceOps.CenterSplit.2")
BUILDS = ("before", "after")
FIELDS = ("build", "side", "round", "entry", "sample", "ns", "vertices", "edges", "faces", "digest")
TRIALS = {32: 11, 320: 5, 1024: 3}
ROUNDS = 3


def capture(programs):
    """Alternate process order and warm each individual operation in every process."""
    rows = []
    for side, trials in TRIALS.items():
        for number in range(1, ROUNDS + 1):
            for build in BUILDS if number % 2 else reversed(BUILDS):
                print(f"Measuring {side} x {side}, round {number}, {build}", flush=True)
                output = subprocess.check_output(
                    [programs[build], str(trials), "--local", str(side)], text=True)
                rows.extend(dict(row, build=build, side=side, round=number)
                            for row in csv.DictReader(io.StringIO(output)))
    return rows


def summarize(rows):
    """Reject missing trials, changed output or a zero duration before reporting speedups."""
    times = {}
    states = {}
    for row in rows:
        side, entry = int(row["side"]), row["entry"]
        state = tuple(int(row[field]) for field in FIELDS[-4:])
        if states.setdefault((side, entry), state) != state:
            raise ValueError(f"Result mismatch at {side} x {side} for {entry}")
        key = side, entry, row["build"], int(row["round"]), int(row["sample"])
        if key in times or int(row["ns"]) <= 0:
            raise ValueError(f"Invalid timing {key}")
        times[key] = int(row["ns"])

    lines = ["# Surface 局部操作耗时", "",
             "同机 Release 并行开关开启，比较本次优化前后的 Turbo Shape。每次只编辑一个元素。"
             "表中为微秒中位数，倍率按未取整的中位数相除。"
             "详见[计时范围](README.md)和[原始记录](local-edits.csv)。", "",
             "| 输入面数 | 项目 | 每版样本 | 优化前 μs | 优化后 μs | 加速比 |",
             "| ---: | --- | ---: | ---: | ---: | ---: |"]
    for side, trials in TRIALS.items():
        for entry in EDITS:
            medians = []
            for build in BUILDS:
                values = [times.pop((side, entry, build, number, sample))
                          for number in range(1, ROUNDS + 1) for sample in range(1, trials + 1)]
                medians.append(statistics.median(values) / 1000)
            before, after = medians
            lines.append(f"| {side * side:,} | `{entry}` | {ROUNDS * trials} | "
                         f"{before:,.3f} | {after:,.3f} | {before / after:,.2f}× |")
    if times:
        raise ValueError(f"Unexpected samples {list(times)[:3]}")
    return "\n".join(lines) + "\n"


def main():
    """Record a new comparison or validate all rows of an existing report."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    parser.add_argument("--measure", nargs=2, type=Path, metavar=("BEFORE", "AFTER"))
    args = parser.parse_args()
    raw = args.output / "local-edits.csv"
    report = args.output / "local-edits.md"
    if args.measure:
        programs = dict(zip(BUILDS, (path.resolve() for path in args.measure), strict=True))
        if programs["before"].samefile(programs["after"]):
            parser.error("Two independently built programs required")
        rows = capture(programs)
        result = summarize(rows)
        args.output.mkdir(exist_ok=True, parents=True)
        with raw.open("w") as stream:
            writer = csv.DictWriter(stream, fieldnames=FIELDS, lineterminator="\n")
            writer.writeheader()
            writer.writerows(rows)
        report.write_text(result)
    else:
        with raw.open() as stream:
            rows = list(csv.DictReader(stream))
        if summarize(rows) != report.read_text():
            raise ValueError("Stale local edit report")
    print(f"Verified {len(rows)} samples across {len(EDITS)} operations")


if __name__ == "__main__":
    main()
