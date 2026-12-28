"""Compare regular Hermite span assembly with the original surface drop operation."""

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
ROOT = HERE.parents[2] / "components/turbo-shape"
SWEEPS = runpy.run_path(str(HERE / "variable-sweeps.py"))
SOURCE = "fbf1484b0176cb02da339dd83a02161742fdaf17fd4dededcc758300e1df2954"

SPAN = r"""
  if (crSurface.GetType() == SmBSplineSurface_TYPE) {
    std::fprintf(stderr, "span %u %u", unsigned(rKnots.GetSize()), unsigned(bDogLeg));
    for (const auto* p : {&crStart, &crEnd})
      std::fprintf(stderr, " %.17g %.17g %.17g %.17g %.17g", p->m_dT,
                   p->m_UVPD[0].x, p->m_UVPD[0].y, p->m_UVPD[1].x, p->m_UVPD[1].y);
    std::fprintf(stderr, "\n");
  }
"""
FLUSH = r"""
  if (crSurface.GetType() == SmBSplineSurface_TYPE) {
    const auto lo = crUVDomain.GetMin(), hi = crUVDomain.GetMax();
    std::fprintf(stderr, "flush %u %.17g %.17g %.17g %.17g %.17g %.17g\n",
                 unsigned(lNumKnots-1), lo.x,lo.y,hi.x,hi.y,dUVTolX,dUVTolY);
    SmTArray<double> knots;
    SER(pNewBSP->GetKnotsAll(knots));
    std::fprintf(stderr, "%u %u", unsigned(pNewBSP->GetDegree()), unsigned(knots.GetSize()));
    for (ULONG i=0;i<knots.GetSize();++i) std::fprintf(stderr," %.17g",knots[i]);
    for (ULONG i=0;i<pNewBSP->GetNumberControlPoints();++i) {
        SmPoint3d p;
        double w;
        SER(pNewBSP->GetControlPoint(SM_CP_HOMOGENEOUS_RATIONAL,i,p,w));
        std::fprintf(stderr," %.17g %.17g %.17g %.17g",p.x,p.y,p.z,w);
    }
    std::fprintf(stderr,"\n");
  }
"""


def build(args, folder):
    code = (args.source / "src/SmSurfaceDropLib.cpp").read_bytes()
    if hashlib.sha256(code).hexdigest() != SOURCE:
        raise ValueError("Expected fixed surface drop revision")
    text = code.decode()
    for marker, probe in [("  // Clamp points into parameter space", SPAN),
                          ("  crCurves.Add( pNewBSP ) ;", FLUSH)]:
        if text.count(marker) != 1:
            raise ValueError(("Review probe", marker))
        text = text.replace(marker, probe + marker)
    (folder / "drop.cpp").write_text(text)
    main = (HERE / "variable-smlib.cc").read_text()
    marker = "        std::cout << row.id_;"
    if main.count(marker) != 1:
        raise ValueError("Review driver")
    (folder / "main.cc").write_text(main.replace(marker, r'std::cerr << "id " << row.id_ << "\n";' + marker))
    subprocess.run([os.environ.get("CXX", "clang++"), "-std=c++20", "-DNDEBUG", "-O3",
                    "-ffp-contract=off", "-isystem", args.source / "inc", "-I", args.source / "src",
                    "-I", HERE, folder / "main.cc", folder / "drop.cpp", args.archive, "-lz",
                    "-o", folder / "observed"], check=True)


def collect(folder, reference, cases):
    data = SWEEPS["encode"](cases).encode()
    actual = subprocess.run([folder / "observed"], input=data, check=True,
                            capture_output=True, timeout=300)
    if actual.stdout != subprocess.check_output([reference], input=data, timeout=300):
        raise ValueError("Observer changed native output")
    return actual.stdout, actual.stderr


def compare(local, seed, status, logs):
    """Check each emitted spline, including intermediate curves on rejected bodies."""
    traces = []
    cases = []
    abandoned = []
    pending = []
    lines = iter(logs.splitlines())
    for line in lines:
        tag, *values = line.split()
        if pending and (tag == b"id" or (tag == b"span" and values[0] == b"0")):
            abandoned[-1] += len(pending)
            pending.clear()
        if tag == b"id":
            if pending or int(values[0]) != len(cases):
                raise ValueError(("Incomplete case", seed, values))
            cases.append([])
            abandoned.append(0)
        elif tag == b"span":
            if int(values[0]) != (len(pending) + 1 if pending else 0) or values[1] != b"0":
                raise ValueError(("Unexpected split or singularity", seed, len(cases), values))
            pending.append(b" ".join(values[2:]))
        elif tag == b"flush":
            if not pending or len(pending) != int(values[0]):
                raise ValueError("Run length mismatch")
            traces.append(b" ".join(values + pending))
            cases[-1].append((len(pending), next(lines)))
            pending.clear()
        else:
            raise ValueError(line)
    if pending:
        abandoned[-1] += len(pending)
    if len(cases) != 1024:
        raise ValueError("Incomplete native batch")
    replay = subprocess.check_output([local], input=b"\n".join(traces) + b"\n", timeout=240)
    actual = iter(replay.splitlines())
    for index, (batch, raw) in enumerate(zip(cases, status.splitlines(), strict=True)):
        key, state = raw.decode().split()[:2]
        if int(key) != index or state not in ("ok", "refused", "invalid-manifold"):
            raise ValueError(("Unexpected status", seed, index, raw[:64]))
        matches = refused = spans = fields = 0
        peak = 0.
        for count, expected in batch:
            spans += count
            record = next(actual)
            if record == b"refused":
                refused += 1
                continue
            a, b = [tuple(map(float, item.split())) for item in (expected, record)]
            if a[:2] != (3, 3 * count + 5) or len(a) != 11 + 15 * count:
                raise ValueError(("Incomplete native spline", seed, index))
            if not all(map(math.isfinite, a + b)):
                raise ValueError("Nonfinite control data")
            fields += len(a)
            peak = max(peak, max(abs(x - y) for x, y in zip(a, b, strict=True)))
            fmt = f"{len(a)}d"
            matches += struct.pack(fmt, *a) == struct.pack(fmt, *b)
        yield [f"0x{seed:X}", index, state, len(batch), spans, fields, matches, refused, peak, abandoned[index]]
    if next(actual, None) is not None:
        raise ValueError("Extra local splines")


def report(output, rows):
    with output.open("w", newline="") as stream:
        writer = csv.writer(stream, lineterminator="\n")
        writer.writerow(["seed", "id", "native", "curves", "spans", "fields", "bit_equal",
                         "local_refused", "max_delta", "unflushed_spans"])
        writer.writerows(rows)
    print(Counter(row[2] for row in rows), [sum(r[i] for r in rows) for i in range(3, 8)],
          max(row[8] for row in rows))
    if not any(row[3] for row in rows) or any(row[3] != row[6] for row in rows):
        raise SystemExit("Dropped curve assembly differs")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("local", "smlib", "source", "archive", "output"):
        parser.add_argument(name, type=Path)
    parser.add_argument("--jobs", type=int, default=4)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="ts-variable-drop-") as tmp:
        folder = Path(tmp)
        build(args, folder)
        rows = []
        for seed in (0x5EED031, 0x5EED032):
            cases = list(enumerate(SWEEPS["generate"](seed)))
            with ThreadPoolExecutor(args.jobs) as pool:
                batches = [pool.submit(collect, folder, args.smlib, cases[j:j + 32])
                           for j in range(0, len(cases), 32)]
                status, logs = zip(*(batch.result() for batch in batches), strict=True)
            rows.extend(compare(args.local, seed, b"".join(status), b"".join(logs)))
        report(args.output, rows)
