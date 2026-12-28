"""Check FlushCurve with the original unbalanced stations, independently of marching."""

import argparse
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
SOURCE = "9b153f0a94260dbb2ff927988351a7892f367b39d3be066671a1517ab99549d0"


def observe(args, data):
    """Read the inputs and outputs of the same call without changing the native result."""
    src = args.source / "src"
    source = (src / "SmFilletIntersector.cpp").read_bytes()
    if hashlib.sha256(source).hexdigest() != SOURCE:
        raise ValueError("Expected the pinned SmFilletIntersector.cpp")
    text = source.decode()
    for name, marker in (("raw", "  // new curve locals"),
                         ("balanced", "  // set the stored fillet-surface OffsetDistances to 0.0")):
        if text.count(marker) != 1:
            raise ValueError(marker)
        probe = r"""
        fprintf(stderr, "STAGE %lu\n", (unsigned long)sPnts.GetSize());
        for (ULONG i = 0; i < sPnts.GetSize(); ++i) {
            auto* p = sPnts[i];
            const auto& x = p->CrvPos();
            const auto& v = p->CrvDeriv();
            fprintf(stderr, "station %.17g %.17g %.17g %.17g %.17g %.17g %.17g\n",
                    p->m_dCurveParameter, x.z, x.x, v.z, v.x, x.y, v.y);
        }
"""
        text = text.replace(marker, probe.replace("STAGE", name) + marker)
    driver = (HERE / "variable-smlib.cc").read_text()
    marker = "std::cout << row.id_;"
    if driver.count(marker) != 1:
        raise ValueError("ambiguous input marker")
    driver = driver.replace(marker, r'std::cerr << "id " << row.id_ << "\n";' + marker)
    with tempfile.TemporaryDirectory(prefix="ts-stations-") as tmp:
        folder = Path(tmp)
        (folder / "driver.cc").write_text(driver)
        (folder / "trace.cc").write_text(text)
        exe = folder / "measure"
        subprocess.run([os.environ.get("CXX", "clang++"), "-std=c++20", "-O3", "-DNDEBUG",
                        "-ffp-contract=off", "-isystem", args.source / "inc", "-I", src,
                        "-I", HERE, folder / "driver.cc", folder / "trace.cc", args.archive,
                        "-lz", "-o", exe], check=True)
        measured = subprocess.run([exe], input=data, capture_output=True, check=True, timeout=600)
    original = subprocess.check_output([args.smlib], input=data, timeout=600)
    if measured.stdout != original:
        raise ValueError("Instrumentation changed native results")
    return original.decode().splitlines(), measured.stderr.decode().splitlines()


def traces(text):
    """Keep extension samples in native order, even after an axial reversal."""
    result = {}
    lines = iter(text)
    for line in lines:
        key, count = line.split()
        count = int(count)
        if key == "id":
            if count in result:
                raise ValueError(("duplicate identifier", count))
            result[count] = bands = []
            continue
        if key == "raw":
            bands.append([])
        if key not in ("raw", "balanced") or len(bands[-1]) != int(key == "balanced"):
            raise ValueError(line)
        points = []
        for _ in range(count):
            tag, *values = next(lines).split()
            point = tuple(map(float, values))
            if tag != "station" or len(point) != 7 or not all(map(math.isfinite, point)):
                raise ValueError("invalid native station")
            points.append(point)
        bands[-1].append(points)
    return result


def compare(i, edge, band, fields):
    """Compare all parameters, then only regenerated points for geometric error."""
    raw, expected = band
    n = int(next(fields))
    if n != len(expected):
        raise ValueError(("station count", i, edge, n, len(expected)))
    source = {p[0] for p in raw}
    lo = min(raw, key=lambda p: abs(p[1] - 6 * edge))
    hi = min(reversed(raw), key=lambda p: abs(p[1] - (6 + 14 * edge)))
    if abs(lo[1] - 6 * edge) > 1.e-8 or abs(hi[1] - (6 + 14 * edge)) > 1.e-8 or lo[0] >= hi[0]:
        raise ValueError(("missing cap", i, edge))
    row = dict(id=i, edge=edge, raw=len(raw), balanced=n, inserted=0, inside=0,
               position=0., tangent=0., inside_position=0., inside_tangent=0.)
    for point in expected:
        t, z, r, dz, dr = (float(next(fields)) for _ in range(5))
        if not all(map(math.isfinite, (t, z, r, dz, dr))) or struct.pack("d", t) != struct.pack("d", point[0]):
            raise ValueError(("station parameter", i, edge, t, point[0]))
        if t in source:
            continue
        position = math.dist((z + edge * 6, r, r), (point[1], point[2], point[5]))
        tangent = math.dist((dz, dr, dr), (point[3], point[4], point[6]))
        row["inserted"] += 1
        row["position"] = max(row["position"], position)
        row["tangent"] = max(row["tangent"], tangent)
        if lo[0] < t < hi[0]:
            row["inside"] += 1
            row["inside_position"] = max(row["inside_position"], position)
            row["inside_tangent"] = max(row["inside_tangent"], tangent)
    return row


def replay(args):
    gen = runpy.run_path(HERE / "variable-sweeps.py")
    cases = list(enumerate(gen["generate"]()))
    data = gen["encode"](cases)
    native, log = observe(args, data.encode())
    samples = traces(log)
    requests = []
    ids = []
    for (i, case), status in zip(cases, native, strict=True):
        index, result, *_ = status.split()
        if int(index) != i or result not in ("ok", "refused"):
            raise ValueError(status)
        if result == "refused":
            continue
        if len(samples[i]) != 2:
            raise ValueError(("missing strips", i))
        line = [gen["encode"]([(i, case)]).strip()]
        for edge, (raw, _) in enumerate(samples[i]):
            line.append(str(len(raw)))
            for t, z, r, dz, dr, _, _ in raw:
                line.extend(map(str, (t, z - 6 * edge, r, dz, dr)))
        ids.append(i)
        requests.append(" ".join(line) + "\n")
    if len(ids) != 1001:
        raise ValueError(("paired", len(ids)))
    result = subprocess.check_output([args.local, "--stations"], input="".join(requests),
                                     text=True, timeout=180)
    rows = []
    for i, line in zip(ids, result.splitlines(), strict=True):
        fields = iter(line.split())
        if int(next(fields)) != i:
            raise ValueError(("identity", i))
        for edge, band in enumerate(samples[i]):
            rows.append(compare(i, edge, band, fields))
        if next(fields, None) is not None:
            raise ValueError("unexpected trailing values")
    with args.output.open("w", newline="") as stream:
        writer = csv.DictWriter(stream, fieldnames=list(rows[0]), lineterminator="\n")
        writer.writeheader()
        writer.writerows(rows)
    for field in ("raw", "balanced", "inserted", "inside"):
        print(field, sum(r[field] for r in rows))
    for field in ("position", "tangent", "inside_position", "inside_tangent"):
        failures = [r for r in rows if r[field] > 1.e-7]
        print(field, "outside", len(failures), "peak", max(r[field] for r in rows))
    if any(r["inside_position"] > 1.e-7 for r in rows):
        raise SystemExit("Physical station regression")
    if args.strict and any(max(r["position"], r["tangent"]) > 1.e-7 for r in rows):
        raise SystemExit("Extended traces differ")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("local", "smlib", "source", "archive", "output"):
        parser.add_argument(name, type=Path)
    parser.add_argument("--strict", action="store_true")
    replay(parser.parse_args())
