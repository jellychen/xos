"""Replay native projection span decisions on the original spatial edge and support net."""

import argparse
from collections import Counter
from concurrent.futures import ThreadPoolExecutor
import csv
import hashlib
import math
import os
from pathlib import Path
import runpy
import struct
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
DROP = runpy.run_path(str(HERE / "variable-drop.py"))

PROBE = r"""
    if (GetType() == SmBSplineSurface_TYPE) {
        if (!logged) {
            const auto* band = dynamic_cast<const SmBSplineSurface*>(this);
            const auto* arc = dynamic_cast<const SmBSplineCurve*>(pCurve);
            if (!band || !arc) std::abort();
            auto emit = [](const auto& p, double w) {
                std::fprintf(stderr, " %.17g %.17g %.17g %.17g",p.x,p.y,p.z,w);
            };
            ULONG n, m;
            double *u, *v;
            SER(band->GetKnotsPointers(n, m, u, v));
            std::fprintf(stderr, "net %u %u", unsigned(band->GetDegree(SM_SP_U)), unsigned(n));
            for (ULONG i = 0; i < n; ++i) std::fprintf(stderr, " %.17g", u[i]);
            std::fprintf(stderr, " %u %u", unsigned(band->GetDegree(SM_SP_V)), unsigned(m));
            for (ULONG j = 0; j < m; ++j) std::fprintf(stderr, " %.17g", v[j]);
            for (ULONG j = 0; j < band->GetNumberControlPoints(SM_SP_V); ++j) {
                for (ULONG i = 0; i < band->GetNumberControlPoints(SM_SP_U); ++i) {
                    SmPoint3d p;
                    double w;
                    SER(band->GetControlPoint(SM_CP_HOMOGENEOUS_RATIONAL,i,j,p,w));
                    emit(p,w);
                }
            }
            SmTArray<double> knots;
            SER(arc->GetKnotsAll(knots));
            std::fprintf(stderr, " %u %u",unsigned(arc->GetDegree()),unsigned(knots.GetSize()));
            for (ULONG i=0; i<knots.GetSize(); ++i) std::fprintf(stderr," %.17g",knots[i]);
            for (ULONG i=0; i<arc->GetNumberControlPoints(); ++i) {
                SmPoint3d p;
                double w;
                SER(arc->GetControlPoint(SM_CP_HOMOGENEOUS_RATIONAL,i,p,w));
                emit(p,w);
            }
            std::fprintf(stderr,"\n");
            logged = true;
        }
        auto lo=sUVDomain.GetMin(), hi=sUVDomain.GetMax();
        std::fprintf(stderr,"span %u %.17g %.17g %.17g %.17g %.17g %.17g %.17g %.17g",
                     unsigned(bSpanPassesTest),dDropToSurf,dDropToSurfParam,dApproxDev,
                     lo.x,lo.y,hi.x,hi.y,double(sApproxTol3d));
        for (auto* p : {&sStart,&sEnd})
            std::fprintf(stderr," %.17g %.17g %.17g %.17g %.17g",p->m_dT,p->m_UVPD[0].x,
                         p->m_UVPD[0].y,p->m_UVPD[1].x,p->m_UVPD[1].y);
        std::fprintf(stderr,"\n");
    }
"""


def build(args, folder):
    source = (args.source / "src/SmSurfaceDropLib.cpp").read_bytes()
    if hashlib.sha256(source).hexdigest() != DROP["SOURCE"]:
        raise ValueError("Expected fixed surface drop revision")
    marker = "// GWC: REMOVED BLOCK - This was an idea"
    text = source.decode()
    begin = "  SM_REF1(bCreatingUVTrimCurve) ;"
    if text.count(begin) != 1:
        raise ValueError("Review projection entry")
    text = text.replace(begin, begin + "\n  bool logged = false;")
    if text.count(marker) != 1:
        raise ValueError("Review span observation site")
    (folder / "accuracy.cpp").write_text(text.replace(marker, PROBE + marker))
    main = (HERE / "variable-smlib.cc").read_text()
    marker = "        std::cout << row.id_;"
    if main.count(marker) != 1:
        raise ValueError("Review driver")
    (folder / "main.cc").write_text(main.replace(marker, r'std::cerr << "id " << row.id_ << "\n";' + marker))
    subprocess.run([os.environ.get("CXX", "clang++"), "-std=c++20", "-DNDEBUG", "-O3",
                    "-ffp-contract=off", "-isystem", args.source / "inc", "-I", args.source / "src",
                    "-I", HERE, folder / "main.cc", folder / "accuracy.cpp", args.archive, "-lz",
                    "-o", folder / "observed"], check=True)



def backward(line):
    """Identify decreasing knots before the validated local basis takes ownership."""
    raw = line.split()
    pos = 1
    width = 1
    for axis in ("u", "v", "edge"):
        degree, count = map(int, raw[pos:pos + 2])
        pos += 2
        knots = list(map(float, raw[pos:pos + count]))
        for i, (a, b) in enumerate(zip(knots, knots[1:])):
            if b < a:
                return [axis, i, a, b, hashlib.sha256(line).hexdigest()]
        pos += count
        width *= count - degree - 1
        if axis != "u":
            pos += 4 * width
            width = 1
    if pos != len(raw):
        raise ValueError("Incomplete spline record")
    return None


def compare(local, seed, status, logs):
    """Compare pass flags and all three returned scalars, including partial failures."""
    payload = bytearray()
    rows = []
    anomalies = []
    expected = []
    for line in logs.splitlines():
        if line.startswith(b"id "):
            index = int(line[3:])
            if index != len(rows):
                raise ValueError("Unexpected case order")
            rows.append(Counter())
            invalid = None
        elif line.startswith(b"net "):
            invalid = backward(line)
            rows[-1]["curves"] += 1
            if invalid:
                anomalies.append([f"0x{seed:X}", index, rows[-1]["curves"], *invalid])
            payload.extend(line + b"\n")
        elif line.startswith(b"span "):
            _, accepted, distance, parameter, deviation, data = line.split(maxsplit=5)
            rows[-1]["tested"] += 1
            rows[-1]["accepted"] += int(accepted)
            expected.append((index, invalid, accepted, distance, parameter, deviation))
            payload.extend(b"span " + data + b"\n")
        else:
            raise ValueError(line[:100])
    output = subprocess.check_output([local], input=payload, timeout=240)
    for (key, invalid, accepted, *values), record in zip(expected, output.splitlines(), strict=True):
        row = rows[key]
        if invalid:
            if invalid[0] != "u" or record != b"invalid-u":
                raise ValueError(("Invalid projection basis accepted", seed, key))
            row["invalid"] += 1
            row["invalid_accepted"] += int(accepted)
            continue
        if record == b"refused":
            row["refused"] += 1
            continue
        passed, *measured = record.split()
        row["decisions"] += passed == accepted
        a, b = list(map(float, values)), list(map(float, measured))
        if not all(map(math.isfinite, a + b)):
            raise ValueError("Nonfinite span result")
        row["equal"] += passed == accepted and struct.pack("3d", *a) == struct.pack("3d", *b)
        for name, x, y in zip(("offset", "parameter", "deviation"), a, b, strict=True):
            row[name] = max(row[name], abs(x - y))
    result = []
    if len(rows) != 1024:
        raise ValueError("Missing models")
    for i, (row, line) in enumerate(zip(rows, status.splitlines(), strict=True)):
        key, state = line.decode().split()[:2]
        if int(key) != i or state not in ("ok", "refused", "invalid-manifold"):
            raise ValueError(("Unexpected result", i, state))
        result.append([f"0x{seed:X}", i, state, *[row[k] for k in FIELDS]])
    return result, anomalies


FIELDS = ("curves", "tested", "accepted", "invalid", "refused", "decisions", "equal",
          "offset", "parameter", "deviation", "invalid_accepted")


def report(path, rows, invalid):
    with path.open("w", newline="") as stream:
        writer = csv.writer(stream, lineterminator="\n")
        writer.writerow(["seed", "id", "native", *FIELDS])
        writer.writerows(rows)
    with path.with_name(path.stem + "-invalid.csv").open("w", newline="") as stream:
        writer = csv.writer(stream, lineterminator="\n")
        writer.writerow(["seed", "id", "curve", "axis", "index", "left", "right", "sha256"])
        writer.writerows(invalid)
    print(len(invalid), [sum(r[k] for r in rows) for k in range(3, 10)],
          [max(r[k] for r in rows) for k in range(10, 13)])


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("local", "smlib", "source", "archive", "output"):
        parser.add_argument(name, type=Path)
    parser.add_argument("--jobs", type=int, default=4)
    parser.add_argument("--strict", action="store_true")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="ts-accuracy-") as tmp:
        folder = Path(tmp)
        build(args, folder)
        rows, invalid = [], []
        for seed in (0x5EED031, 0x5EED032):
            cases = list(enumerate(DROP["SWEEPS"]["generate"](seed)))
            with ThreadPoolExecutor(args.jobs) as pool:
                batches = [pool.submit(DROP["collect"], folder, args.smlib, cases[j:j + 32])
                           for j in range(0, len(cases), 32)]
                status, logs = zip(*(batch.result() for batch in batches), strict=True)
            results, errors = compare(args.local, seed, b"".join(status), b"".join(logs))
            rows.extend(results)
            invalid.extend(errors)
        report(args.output, rows, invalid)
        if any(row[4] != row[9] + row[6] for row in rows):
            raise SystemExit("Native span mismatch on ordered knots")
        if args.strict and any(row[4] != row[9] for row in rows):
            raise SystemExit("Incomplete native span agreement")
