"""Record rejected restoration attempts directly in the unmodified native trace algorithm."""

import argparse
import csv
import hashlib
import os
from pathlib import Path
import runpy
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
STRIDE = runpy.run_path(str(HERE / "variable-stride.py"))


def build(args, folder):
    src = args.source / "src"
    raw = (src / "SmSurfaceIntersector.cpp").read_bytes()
    if hashlib.sha256(raw).hexdigest() != STRIDE["SOURCE"]:
        raise ValueError("Unexpected native intersector revision")
    code = raw.decode()
    restore = code.index("              SER(ComputeNextPoint(*pTSP, dStepSize")
    pos = code.index("              if (bFoundGoodPoint)", restore)
    code = code[:pos] + r"""
              if (!bFoundGoodPoint) {
                  const auto& p = pNextTSP->CrvPos();
                  fprintf(stderr, "reject %.17g %.17g %.17g %.17g %.17g %.17g %.17g %.17g %.17g\n",
                          dStepSize, dAngleFound, m_dThisAngTolRad, pTSP->m_dCurveParameter,
                          pNextTSP->m_dCurveParameter, p.x, p.y, p.z,
                          p.DistanceBetween(pTSP->CrvPos()));
              }
""" + code[pos:]
    pos = code.index("          SER( AddPointToCurve( *pNextTSP ));", pos)
    code = code[:pos] + r"""
          if (!bFoundGoodPoint)
              fprintf(stderr, "append %.17g\n", pNextTSP->m_dCurveParameter);
""" + code[pos:]
    driver = (HERE / "variable-smlib.cc").read_text()
    marker = "std::cout << row.id_;"
    if driver.count(marker) != 1:
        raise ValueError("Ambiguous driver marker")
    driver = driver.replace(marker, r'std::cerr << "id " << row.id_ << "\n";' + marker)
    (folder / "driver.cc").write_text(driver)
    (folder / "trace.cc").write_text(code)
    exe = folder / "trace"
    subprocess.run([os.environ.get("CXX", "clang++"), "-std=c++20", "-O3", "-DNDEBUG",
                    "-ffp-contract=off", "-isystem", args.source / "inc", "-I", src, "-I", HERE,
                    folder / "driver.cc", folder / "trace.cc", args.archive, "-lz", "-o", exe],
                   check=True)
    return exe


def measure(args, exe):
    rows = {}
    for seed, batch in (("0x5EED031", "sweeps"), ("0x5EED032", "holdout")):
        with (HERE / f"variable-step-{batch}.csv").open() as stream:
            cases = list(csv.DictReader(stream))
        data = "".join(r["input"] + "\n" for r in cases).encode()
        run = subprocess.run([exe], input=data, capture_output=True, check=True, timeout=600)
        if run.stdout != subprocess.check_output([args.reference], input=data, timeout=600):
            raise ValueError("Native result changed")
        ids = []
        for line in run.stderr.decode().splitlines():
            event, *values = line.split()
            if event == "id":
                ids.append(values[0])
                key = seed, values[0]
            elif event == "reject" and key not in rows and len(values) == 9:
                rows[key] = values + [""]
            elif event == "append" and key in rows and not rows[key][-1]:
                rows[key][-1] = values[0]
            else:
                raise ValueError(line)
        if ids != [r["id"] for r in cases] or len(ids) != 1024:
            raise ValueError("Incomplete native batch")
    with args.output.open("w", newline="") as stream:
        writer = csv.writer(stream, lineterminator="\n")
        writer.writerow(("seed", "id", "step", "angle", "limit", "start", "candidate", "x",
                         "y", "z", "distance", "appended_parameter"))
        for key, row in rows.items():
            writer.writerow((*key, *row))
    if rows.keys() != STRIDE["REJECTED_RESTORES"].keys():
        raise ValueError("Rejected restoration set changed")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("source", "archive", "reference", "output"):
        parser.add_argument(name, type=Path)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as tmp:
        measure(args, build(args, Path(tmp)))
