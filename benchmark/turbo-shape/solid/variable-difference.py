"""Replay one-sided derivatives on the actual native sample pair and step."""

import argparse
import csv
import hashlib
import math
import os
from pathlib import Path
import runpy
import subprocess
import tempfile
from concurrent.futures import ThreadPoolExecutor

HERE = Path(__file__).resolve().parent
TRACE = runpy.run_path(str(HERE / "variable-reverse.py"))
DIGEST = "ef8d1ddbd677a49947ea5b4dd2b1f45f1282e6b46084ae93c1c2490b4248a783"


def build(source, archive, folder, observer=None):
    src = source / "src"
    raw = (src / "SmFilletSolver.cpp").read_bytes()
    if hashlib.sha256(raw).hexdigest() != DIGEST:
        raise ValueError("Review the fixed finite difference implementation")
    text = raw.decode()
    start = text.index("SmStatus SmFilletSolver::ComputePointValues")
    site = text.index("// In the tangent case", text.index("sDiff / dStep", start))
    probe = r"""
      if (bFoundForw != bFoundBack) {
          const auto& t = rTsectPnt.CrvDeriv();
          std::fprintf(stderr, "side %d %.17g %.17g %.17g %.17g %.17g %.17g %.17g %.17g %.17g %.17g\n",
                       int(bFoundForw), dStep, sStepPtForw.x, sStepPtForw.y, sStepPtForw.z,
                       sStepPtBack.x, sStepPtBack.y, sStepPtBack.z, t.x, t.y, t.z);
      }
"""
    driver = (HERE / "variable-smlib.cc").read_text()
    marker = "        std::cout << row.id_;"
    if driver.count(marker) != 1:
        raise ValueError("Review sweep driver")
    (folder / "main.cc").write_text(driver.replace(marker, r'std::cerr << "id " << row.id_ << "\n";' + marker))
    (folder / "solve.cc").write_text(text[:site] + (observer or probe) + text[site:])
    subprocess.run([os.environ.get("CXX", "clang++"), "-std=c++20", "-O3", "-DNDEBUG",
                    "-ffp-contract=off", "-isystem", source / "inc", "-I", src, "-I", HERE,
                    "-include", "cstdio", folder / "main.cc", folder / "solve.cc",
                    archive, "-lz", "-o", folder / "observe"], check=True)


def compare(seed, log, local):
    laws = TRACE["SWEEPS"]["encode"](enumerate(TRACE["SWEEPS"]["generate"](seed)))
    widths = subprocess.check_output([local, "--end-widths"], text=True, input=laws)
    with (HERE / "variable-width.csv").open() as history:
        baseline = [r for r in csv.DictReader(history) if r["seed"] == hex(seed)]
    rows = []
    for old, line in zip(baseline, widths.splitlines(), strict=True):
        index, edge, solved = map(int, line.split())
        if index != int(old["id"]) or edge != int(old["edge"]):
            raise ValueError(line)
        if edge == 0:
            rows.append(dict(seed=hex(seed), id=index, forward=0, backward=0, mismatches=0))
        rows[-1].update({f"native{edge}": old["native"], f"solved{edge}": solved})
    requests, expected = [], []
    index = -1
    shortcut = 0
    for line in log.splitlines():
        tag, *fields = line.split()
        if tag == "id":
            index += 1
            if index != int(fields[0]):
                raise ValueError(line)
        elif tag == "side" and index >= 0 and len(fields) == 11:
            rows[index][{"0": "backward", "1": "forward"}[fields[0]]] += 1
            requests.append(" ".join(fields[1:8]) + "\n")
            native = tuple(map(TRACE["bits"], fields[8:]))
            expected.append((index, native))
            # Quantify the rounding change if the step division is elided.
            x, y, z, a, b, c = map(float, fields[2:8])
            dx, dy, dz = x - a, y - b, z - c
            length = math.sqrt(dx * dx + dy * dy + dz * dz)
            shortcut += tuple(TRACE["bits"](d / length) for d in (dx, dy, dz)) != native
        else:
            raise ValueError(line)
    if index + 1 != len(rows):
        raise ValueError("Incomplete capture")
    output = subprocess.check_output([local, "--difference"], text=True, input="".join(requests))
    for (index, native), line in zip(expected, output.splitlines(), strict=True):
        rows[index]["mismatches"] += tuple(map(int, line.split())) != native
    print(hex(seed), "without step division", shortcut)
    return rows


def write(rows, output):
    with output.open("w", newline="") as out:
        writer = csv.DictWriter(out, fieldnames=rows[0], lineterminator="\n")
        writer.writeheader()
        writer.writerows(rows)
    for key in ("forward", "backward", "mismatches"):
        print(key, sum(r[key] for r in rows))
    if any(r["mismatches"] for r in rows):
        raise SystemExit("One-sided tangent replay differs")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("source", "archive", "reference", "local", "output"):
        parser.add_argument(name, type=Path)
    parser.add_argument("--jobs", type=int, default=3)
    args = parser.parse_args()
    rows = []
    with tempfile.TemporaryDirectory() as tmp, ThreadPoolExecutor(args.jobs) as pool:
        folder = Path(tmp)
        build(args.source, args.archive, folder)
        for seed in (0x5EED031, 0x5EED032):
            cases = list(enumerate(TRACE["SWEEPS"]["generate"](seed)))
            batches = [cases[i:i+32] for i in range(0, len(cases), 32)]
            logs = pool.map(lambda batch: TRACE["capture"](folder, args.reference, batch), batches)
            rows.extend(compare(seed, "".join(logs), args.local))
    write(rows, args.output)


if __name__ == "__main__":
    main()
