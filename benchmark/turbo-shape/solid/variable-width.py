"""Record the section width selected by each native support before endpoint correction."""

import argparse
import csv
import hashlib
import os
from pathlib import Path
import runpy
import subprocess
import tempfile
from concurrent.futures import ThreadPoolExecutor

HERE = Path(__file__).resolve().parent
TRACE = runpy.run_path(str(HERE / "variable-reverse.py"))
FRAMES = runpy.run_path(str(HERE / "variable-frames.py"))


def build(source, archive, folder):
    src = source / "src"
    raw = (src / "SmFilletStandardSolver.cpp").read_bytes()
    if hashlib.sha256(raw).hexdigest() != FRAMES["SOLVER"]:
        raise ValueError("Review circular solver")
    solver = raw.decode()
    driver = (HERE / "variable-smlib.cc").read_text()
    case = "        std::cout << row.id_;"
    band = "  // track max/min number of knots in cross-section curves"
    profile = "                      // track max/min number of unique knots"
    if any(text.count(token) != 1 for text, token in ((driver, case), (solver, band), (solver, profile))):
        raise ValueError("Review observation sites")
    driver = driver.replace(case, r'std::cerr << "case " << row.id_ << "\n";' + case)
    solver = solver.replace(band, r'std::fprintf(stderr, "band\n");' + band)
    capture = r"""
                      {
                          std::fprintf(stderr,"arc %u %u %.17g %.17g %.17g %.17g\n",
                                       unsigned(lKnotIndex), unsigned(pArc->GetNumberControlPoints()),
                                       sCentPV[0].x, sP2.y, sCentPV[0].y, sCentPV[0].z);
                      }
"""
    (folder / "driver.cc").write_text(driver)
    (folder / "solver.cc").write_text(solver.replace(profile, capture + profile))
    subprocess.run([os.environ.get("CXX", "clang++"), "-std=c++20", "-O3", "-DNDEBUG",
                    "-ffp-contract=off", "-isystem", source / "inc", "-I", src, "-I", HERE,
                    "-include", "cstdio", folder / "driver.cc", folder / "solver.cc",
                    archive, "-lz", "-o", folder / "observe"], check=True)

def compare(seed, log, local):
    """Pass only two rail distances and the center offset into the independent replay."""
    frames = {}
    for line in log.splitlines():
        tag, *values = line.split()
        if tag == "case":
            index = int(values[0])
            if index != len(frames):
                raise ValueError(line)
            frames[index] = []
        elif tag == "band":
            frames[index].append([])
        elif tag == "arc":
            station, count, first, other, radius, z = values
            frames[index][-1].append((int(station), int(count), first, other, radius, float(z)))
        else:
            raise ValueError(line)
    if len(frames) != 1024 or any(len(group) not in (1, 2) for group in frames.values()):
        raise ValueError("Unexpected native band count")
    requests = []
    for group in frames.values():
        for band in group:
            if not band:
                raise ValueError("No noncollapsed arcs")
            requests.append(str(len(band)) + "\n")
            requests.extend(f"{a} {b} {r}\n" for _, _, a, b, r, _ in band)
    output = subprocess.check_output([local, "--widths"], text=True, input="".join(requests))
    replay = iter(map(int, output.splitlines()))
    laws = TRACE["SWEEPS"]["encode"](enumerate(TRACE["SWEEPS"]["generate"](seed)))
    output = subprocess.check_output([local, "--solved-widths"], text=True, input=laws)
    lines = iter(output.splitlines())
    rows = []
    for index, group in frames.items():
        for edge in (0, 1):
            i, e, solved = map(int, next(lines).split())
            if i != index or e != edge:
                raise ValueError((index, edge, i, e))
            row = dict(seed=hex(seed), id=index, edge=edge, stations=0, wide=0,
                       interior_wide=0, native="", replay="", solved=solved)
            if edge < len(group):
                band = group[edge]
                low, high = (0., 6.) if edge == 0 else (6., 20.)
                row.update(stations=len(band), wide=sum(n > 5 for _, n, *_ in band),
                           interior_wide=sum(n > 5 and low <= z <= high for _, n, *_, z in band),
                           native=max(x[1] for x in band), replay=next(replay))
            rows.append(row)
    if next(lines, None) is not None or next(replay, None) is not None:
        raise ValueError("Extra comparison output")
    return rows


def write(rows, output):
    with output.open("w", newline="") as out:
        writer = csv.DictWriter(out, fieldnames=rows[0], lineterminator="\n")
        writer.writeheader()
        writer.writerows(rows)
    paired = [r for r in rows if r["native"]]
    print("bands", len(paired), "stations", sum(r["stations"] for r in paired),
          "replay", sum(r["replay"] == r["native"] for r in paired),
          "solved", sum(r["solved"] == r["native"] for r in paired))
    if any(r["replay"] != r["native"] for r in paired):
        raise SystemExit("Same-input section widths differ")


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
