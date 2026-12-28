"""Compare CPU time inside the retained-body edit, excluding stock setup and grid checks."""

import argparse
import csv
import os
from pathlib import Path
import runpy
import statistics
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2] / "components/turbo-shape"
SWEEPS = runpy.run_path(str(HERE / "variable-sweeps.py"))


def build(folder, args):
    driver = (HERE.parent / "solid-variable-compare.cc").read_text()
    start = driver.index("            const auto       edited =", driver.index("void Traced("))
    stop = driver.index("            Require(", start)
    driver = (driver[:start] + "            const auto begin = std::clock();\n" +
              driver[start:stop] + r'''
            const auto elapsed = std::clock() - begin;
            std::cerr << row.id_ << ' ' << (edited ? 1 : 0) << ' '
                      << 1.e6 * elapsed / CLOCKS_PER_SEC << '\n';
''' + driver[stop:])
    cut = driver.index("    Mesh(out);", driver.index("void Traced("))
    driver = driver[:cut] + "    return;\n" + driver[driver.index("\n}", cut):]
    source = folder / "time.cc"
    source.write_text("#include <ctime>\n" + driver)
    subprocess.run([os.environ.get("CXX", "clang++"), "-std=c++20", "-O3", "-DNDEBUG",
                    "-DTS_SERIAL=1", "-DGLM_ENABLE_EXPERIMENTAL", "-ffp-contract=off",
                    "-I", ROOT, "-I", HERE.parent, "-isystem", args.glm,
                    source, args.kernel, "-Wl,-dead_strip", "-o", folder / "time"], check=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("glm", "kernel", "output"):
        parser.add_argument(name, type=Path)
    args = parser.parse_args()
    # Four regularly spaced laws in each of the eight groups for each seed.
    cases = [(i, law) for seed in (0x5EED031, 0x5EED032)
             for i, law in enumerate(SWEEPS["generate"](seed)) if i % 32 == 23]
    data = SWEEPS["encode"](cases).encode()
    rows = []
    with tempfile.TemporaryDirectory() as temp:
        folder = Path(temp)
        build(folder, args)
        modes = ("bidirectional", "sections")
        for i in range(4):
            row = {"run": i+1}
            statuses = []
            for mode in modes[::1 if i % 2 == 0 else -1]:
                result = subprocess.run([folder / "time", "--" + mode], input=data,
                                        capture_output=True, check=True, timeout=180)
                table = [line.split() for line in result.stderr.splitlines()]
                states = [(int(idx), int(ok)) for idx, ok, _ in table]
                if [idx for idx, _ in states] != [idx for idx, _ in cases]:
                    raise ValueError("Different samples")
                statuses.append(states)
                row[mode] = sum(float(us) for _, _, us in table) / 1000.
            if statuses[0] != statuses[1]:
                raise ValueError("Different failure sets")
            row["successful"] = sum(ok for _, ok in statuses[0])
            rows.append(row)
            print(row, flush=True)
    with args.output.open("w", newline="") as out:
        writer = csv.DictWriter(out, fieldnames=rows[0], lineterminator="\n")
        writer.writeheader()
        writer.writerows(rows)
    print({mode: statistics.median(row[mode] for row in rows) for mode in modes})


if __name__ == "__main__":
    main()
