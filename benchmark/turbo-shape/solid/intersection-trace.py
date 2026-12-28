"""Observe the regular multi-station branch of SmSurfaceIntersector::FlushCurve."""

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
SWEEPS = runpy.run_path(str(HERE / "variable-sweeps.py"))
SOURCE = "d0c03778abd0345e0c1fd85950b5034812c17d10e92e63d8628d6e4c2e8679c0"
INPUT = r"""
    std::fprintf(stderr,"input %u %.17g %d\n",unsigned(sPnts.GetSize()),m_dThisApproxTol3d,int(sPnts[0]->m_ePointType==SM_IP_TANGENT_CURVE));
    for (ULONG j=0;j<sPnts.GetSize();++j) {
        auto* p=sPnts[j];
        auto vector=[](const auto& a){std::fprintf(stderr," %.17g %.17g",a.x,a.y);};
        std::fprintf(stderr,"%.17g",p->m_dCurveParameter);
        vector(p->CrvPos());
        std::fprintf(stderr," %.17g",p->CrvPos().z);
        vector(p->CrvDeriv());
        std::fprintf(stderr," %.17g",p->CrvDeriv().z);
        for(unsigned k=0;k<2;++k){vector(p->UVPos(k)); vector(p->UVDeriv(k));}
        std::fprintf(stderr," %.17g %.17g\n",p->m_dDeviation,p->m_dTangentPlaneAngleRad);
    }
"""
OUTPUT = r"""
    std::fprintf(stderr,"output %.17g %d\n",rDeviations.GetLast(),
        eCurveType==SM_TC_TANGENT ? 1 : eCurveType==SM_TC_NEAR_TANGENT ? 2 : 0);
    for(auto* raw:{r3DCurves.GetLast(),rSurface1UVCurves.GetLast(),rSurface2UVCurves.GetLast()}) {
        const auto* arc=static_cast<const SmBSplineCurve*>(raw);
        SmTArray<double> knots;
        SER(arc->GetKnotsAll(knots));
        std::fprintf(stderr,"%u %u",unsigned(arc->GetDegree()),unsigned(knots.GetSize()));
        for(ULONG j=0;j<knots.GetSize();++j)std::fprintf(stderr," %.17g",knots[j]);
        for(ULONG j=0;j<arc->GetNumberControlPoints();++j){
            double w;
            SmPoint3d p;
            SER(arc->GetControlPoint(SM_CP_HOMOGENEOUS_RATIONAL,j,p,w));
            std::fprintf(stderr," %.17g %.17g %.17g %.17g",p.x,p.y,p.z,w);
        }
        std::fprintf(stderr,"\n");
    }
"""


def build(args, folder):
    src = args.source / "src"
    source = (src / "SmSurfaceIntersector.cpp").read_bytes()
    if hashlib.sha256(source).hexdigest() != SOURCE:
        raise ValueError("Expected pinned surface intersector")
    text = source.decode()
    start = "  double dMaxDeviation = sPnts[0]->m_dDeviation;"
    end = "\n  rCurveTypes.Add(eCurveType);"
    driver = (HERE / "variable-smlib.cc").read_text()
    marker = "std::cout << row.id_;"
    if text.count(start) != 1 or text.count(end) != 1 or driver.count(marker) != 1:
        raise ValueError("Ambiguous observer markers")
    driver = driver.replace(marker, r'std::cerr << "id " << row.id_ << "\n";' + marker)
    (folder / "driver.cc").write_text(driver)
    (folder / "trace.cc").write_text(text.replace(start, INPUT + start).replace(end, end + OUTPUT))
    subprocess.run([os.environ.get("CXX", "clang++"), "-std=c++20", "-O3", "-DNDEBUG",
                    "-ffp-contract=off", "-isystem", args.source / "inc", "-I", src, "-I", HERE,
                    folder / "driver.cc", folder / "trace.cc", args.archive, "-lz", "-o",
                    folder / "observed"], check=True)


def collect(args, folder, seed):
    cases = list(enumerate(SWEEPS["generate"](seed)))

    def batch(start):
        data = SWEEPS["encode"](cases[start:start + 64]).encode()
        actual = subprocess.run([folder / "observed"], input=data, capture_output=True,
                                timeout=300, check=True)
        if actual.stdout != subprocess.check_output([args.smlib], input=data, timeout=300):
            raise ValueError("Observer changed the native output")
        return actual.stdout, actual.stderr

    with ThreadPoolExecutor(args.jobs) as pool:
        results = pool.map(batch, range(0, len(cases), 64))
        statuses, logs = zip(*results, strict=True)
    return b"".join(statuses).decode(), b"".join(logs).decode()

def bits(values):
    if not all(map(math.isfinite, values)):
        raise ValueError("Nonfinite trace output")
    return struct.pack(f"{len(values)}d", *values)


def compare(local, seed, status, log):
    """Include intermediate curves even if later shell construction fails."""
    lines = iter(log.splitlines())
    calls = []
    inputs = []
    counts = Counter()
    ids = []
    for line in lines:
        tag, fields = line.split(" ", 1)
        if tag == "id":
            index = int(fields)
            ids.append(index)
            continue
        if tag != "input":
            raise ValueError(line)
        n = int(fields.split()[0])
        inputs.append(fields)
        inputs.extend(next(lines) for _ in range(n))
        header = next(lines).split()
        if header[0] != "output":
            raise ValueError(header)
        data = [list(map(float, next(lines).split())) for _ in range(3)]
        knots = int(data[0][1])
        if any(row[0] != 3 or row[1] != knots or len(row) != 2 + knots + 4 * (knots - 4)
               or row[2:2 + knots] != data[0][2:2 + knots] for row in data):
            raise ValueError(("Unexpected native curve", index))
        counts[index] += 1
        expected = list(map(float, header[1:])) + sum(data, [])
        calls.append((index, n, knots, expected))
    if ids != list(range(1024)):
        raise ValueError("Missing input markers")
    request = "\n".join(inputs) + "\n"
    result = subprocess.check_output([local], input=request, text=True, timeout=180)
    actual = iter(result.splitlines())
    totals = {i: [0, 0, 0, 0, 0.] for i in ids}
    for index, n, knots, expected in calls:
        header = next(actual).split()
        if header[0] != "output":
            raise ValueError(("Local trace refused", seed, index))
        values = list(map(float, header[1:]))
        for _ in range(3):
            values.extend(map(float, next(actual).split()))
        peak = max(abs(x - y) for x, y in zip(expected, values, strict=True))
        row = totals[index]
        row[0] += n
        row[1] += 3 * (knots - 4)
        row[2] += len(expected)
        row[3] += int(bits(expected) == bits(values))
        row[4] = max(row[4], peak)
    if next(actual, None) is not None:
        raise ValueError("Unexpected local output")
    for i, line in zip(ids, status.splitlines(), strict=True):
        key, outcome = line.split()[:2]
        if int(key) != i:
            raise ValueError(("Unexpected sequence", key, i))
        yield [f"0x{seed:X}", i, outcome, counts[i], *totals[i]]


def report(args, batches):
    rows = [r for seed, status, log in batches for r in compare(args.local, seed, status, log)]
    with args.output.open("w", newline="") as stream:
        writer = csv.writer(stream, lineterminator="\n")
        writer.writerow(["seed", "id", "native", "traces", "stations", "controls", "values",
                         "bit_equal", "max_delta"])
        writer.writerows(rows)
    print([sum(col) for col in list(zip(*rows))[3:8]], max(row[8] for row in rows))
    if not any(row[3] for row in rows) or any(row[3] != row[7] for row in rows):
        raise SystemExit("Intersection trace differs")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("local", "smlib", "source", "archive", "output"):
        parser.add_argument(name, type=Path)
    parser.add_argument("--jobs", type=int, default=4)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="ts-intersection-") as tmp:
        folder = Path(tmp)
        build(args, folder)
        report(args, ((s, *collect(args, folder, s)) for s in (0x5EED031, 0x5EED032)))

