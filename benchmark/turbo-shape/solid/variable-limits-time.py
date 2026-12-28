"""Measure CPU time on identical dense outputs while retaining every changed or refused case."""

import argparse
import csv
import os
from pathlib import Path
import runpy
import statistics
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
TIME = runpy.run_path(str(HERE / "variable-width-time.py"))


def run(args, folder):
    cases = [(seed, i, law) for seed in (0x5EED031, 0x5EED032)
             for i, law in enumerate(TIME["SWEEPS"]["generate"](seed)) if i % 32 == 23]
    data = TIME["SWEEPS"]["encode"]([(i, law) for _, i, law in cases]).encode()
    rows = [dict(seed=hex(seed), id=i) for seed, i, _ in cases]
    modes = ("before", "after")
    dense = {}
    for mode in modes:
        work = folder / mode
        work.mkdir()
        kernel = getattr(args, mode)
        TIME["build"](work, argparse.Namespace(kernel=kernel, glm=args.glm))
        subprocess.run([os.environ.get("CXX", "clang++"), "-std=c++20", "-O3", "-DNDEBUG",
                        "-DTS_SERIAL=1", "-DGLM_ENABLE_EXPERIMENTAL", "-ffp-contract=off",
                        "-I", TIME["ROOT"], "-isystem", args.glm,
                        HERE.parent / "solid-variable-compare.cc", kernel,
                        "-Wl,-dead_strip", "-o", work / "grid"], check=True)
        dense[mode] = subprocess.check_output([work / "grid", "--sections"], input=data).splitlines()
    for row, a, b in zip(rows, dense["before"], dense["after"], strict=True):
        row.update(before=int(a.split()[1] == b"ok"), after=int(b.split()[1] == b"ok"),
                   identical=int(a == b))
    for i in range(4):
        for mode in modes[::1 if i % 2 == 0 else -1]:
            result = subprocess.run([folder / mode / "time", "--sections"], input=data,
                                    capture_output=True, check=True, timeout=180)
            for row, line in zip(rows, result.stderr.splitlines(), strict=True):
                index, ok, us = line.split()
                if (int(index), int(ok)) != (row["id"], row[mode]):
                    raise ValueError(("Unstable result", mode, row))
                row[f"{mode}_us_{i}"] = float(us)
    identical = [r for r in rows if r["identical"] and r["before"]]
    print("identical successful", len(identical))
    for mode in modes:
        print(mode, statistics.median(sum(r[f"{mode}_us_{i}"] for r in identical) / 1000.
                                      for i in range(4)))
    with args.output.open("w", newline="") as out:
        writer = csv.DictWriter(out, fieldnames=rows[0], lineterminator="\n")
        writer.writeheader()
        writer.writerows(rows)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("glm", "before", "after", "output"):
        parser.add_argument(name, type=Path)
    with tempfile.TemporaryDirectory() as tmp:
        run(parser.parse_args(), Path(tmp))
