"""Replay horizontal cap loops from the pinned SmFace integration call."""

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
SOURCE = "6a991a19e85f4e078d36d5caf0a6212f903c8688bb79509e19e9fe380e630580"
SWEEPS = runpy.run_path(str(HERE / "variable-sweeps.py"))
PLANE = r"""
    if (const auto* plane = dynamic_cast<const SmPlane*>(GetSurface())) {
        const auto& frame = plane->GetPosition();
        if (std::abs(frame.GetZAxis().z) > .999) {
            auto emit = [](const auto& p) { std::fprintf(stderr, " %.17g %.17g %.17g", p.x, p.y, p.z); };
            std::fprintf(stderr, "%.17g %.17g %.17g %.17g %.17g %.17g", dTotalArea, dTotalVolume,
                         dSign, GetUVDomain().GetMin().y, dEstimatedArea, dOriginDistance);
            emit(frame.GetOrigin());
            emit(frame.GetXAxis() * plane->GetUVScale().x);
            emit(frame.GetYAxis() * plane->GetUVScale().y);
"""
TRIMS = r"""
            std::fprintf(stderr, " %u", unsigned(sUVCurves2.GetSize()));
            for (ULONG i = 0; i < sUVCurves2.GetSize(); ++i) {
                const auto* arc = sUVCurves2[i];
                SmTArray<double> knots;
                SER(arc->GetKnotsAll(knots));
                std::fprintf(stderr, " %u %u", unsigned(arc->GetDegree()), unsigned(knots.GetSize()));
                for (ULONG j = 0; j < knots.GetSize(); ++j) std::fprintf(stderr, " %.17g", knots[j]);
                for (ULONG j = 0; j < arc->GetNumberControlPoints(); ++j) {
                    SmPoint3d p;
                    double w;
                    SER(arc->GetControlPoint(SM_CP_HOMOGENEOUS_RATIONAL, j, p, w));
                    emit(p);
                    std::fprintf(stderr, " %.17g", w);
                }
            }
            std::fprintf(stderr, "\n");
        }
    }
"""


def build(args, folder, support=PLANE):
    """Only the reference executable receives the temporary observer."""
    source = (args.source / "src/SmFace.cpp").read_bytes()
    if hashlib.sha256(source).hexdigest() != SOURCE:
        raise ValueError("Expected pinned SmFace.cpp")
    marker = "    rdDeltaArea = dTotalArea;"
    text = source.decode()
    if text.count(marker) != 1:
        raise ValueError("Review face accumulator")
    trace = folder / "face.cpp"
    trace.write_text(text.replace(marker, support + TRIMS + marker))
    flags = [os.environ.get("CXX", "clang++"), "-std=c++20", "-O3", "-DNDEBUG",
             "-ffp-contract=off"]
    subprocess.run([*flags, "-isystem", args.source / "inc", "-I", args.source / "src",
                    "-I", HERE, HERE / "variable-smlib.cc", trace, args.archive, "-lz",
                    "-o", folder / "observed"], check=True)
    subprocess.run([*flags, "-DGLM_ENABLE_EXPERIMENTAL", "-DTS_SERIAL=1", "-I", ROOT,
                    "-isystem", args.glm, "-include", ROOT / "solid/topo/patch-mass.cc",
                    HERE / "variable-caps.cc", args.kernel, "-o", folder / "replay"], check=True)


def batch(folder, reference, cases):
    data = SWEEPS["encode"](cases).encode()
    actual = subprocess.run([folder / "observed"], input=data, check=True,
                            capture_output=True, timeout=300)
    if actual.stdout != subprocess.check_output([reference], input=data, timeout=300):
        raise ValueError("Observer changed the original output")
    return actual.stdout, actual.stderr


def inspect(seed, native, trims, replay):
    """Pair by native status, preserving every failure in the denominator."""
    records = iter(zip(trims.splitlines(), replay.splitlines(), strict=True))
    inputs = list(SWEEPS["generate"](seed))
    for i, (_, line) in enumerate(zip(inputs, native.splitlines(), strict=True)):
        fields = line.decode().split()
        if int(fields[0]) != i or fields[1] not in ("ok", "refused", "invalid-manifold"):
            raise ValueError(("Native status", seed, i))
        key = [f"0x{seed:X}", i, fields[1]]
        if fields[1] != "ok":
            yield key + [""] * 9
            continue
        pair = sorted((next(records), next(records)), key=lambda r: float(r[0].split()[8]))
        for (name, z), (original, local) in zip((("bottom", 0.), ("top", 20.)), pair, strict=True):
            a, v, payload = original.split(maxsplit=2)
            frame = payload.split(maxsplit=14)
            if float(frame[6]) != z or int(frame[13]) not in (4, 5):
                raise ValueError(("Cap order", seed, i, name))
            area, volume = float(a), float(v)
            uv, flux, fan, spatial = map(float, local.split())
            if not all(map(math.isfinite, (area, volume, uv, flux, fan, spatial))):
                raise ValueError(("Nonfinite measurement", seed, i, name))
            bits = struct.pack("dd", area, volume) == struct.pack("dd", uv, flux)
            yield key + [name, int(frame[13]), area, volume, int(bits), uv - area, flux - volume,
                         fan - area, spatial - volume]
    if next(records, None) is not None:
        raise ValueError("Unexpected cap")


def run(args, folder):
    rows = []
    for seed in (0x5EED031, 0x5EED032):
        cases = list(enumerate(SWEEPS["generate"](seed)))
        with ThreadPoolExecutor(args.jobs) as pool:
            futures = [pool.submit(batch, folder, args.smlib, cases[j:j + 64])
                       for j in range(0, len(cases), 64)]
            output, logs = zip(*(f.result() for f in futures), strict=True)
        trims = b"".join(logs)
        payload = b"".join(line.split(maxsplit=2)[2] + b"\n" for line in trims.splitlines())
        local = subprocess.check_output([folder / "replay"], input=payload, timeout=180)
        rows.extend(inspect(seed, b"".join(output), trims, local))
    with args.output.open("w", newline="") as stream:
        writer = csv.writer(stream, lineterminator="\n")
        writer.writerow(["seed", "id", "native", "cap", "edges", "area", "volume", "uv_bits",
                         "uv_area_delta", "uv_volume_delta", "fan_area_delta", "fan_volume_delta"])
        writer.writerows(rows)
    valid = [row for row in rows if row[3]]
    print(Counter(row[2] for row in rows), "bit equal", sum(r[7] for r in valid))
    if not valid or any(not r[7] or max(map(abs, r[8:])) > 1.e-7 for r in valid):
        raise SystemExit("Cap replay mismatch")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("smlib", "source", "archive", "glm", "kernel", "output"):
        parser.add_argument(name, type=Path)
    parser.add_argument("--jobs", type=int, default=4)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="ts-variable-caps-") as tmp:
        build(args, Path(tmp))
        run(args, Path(tmp))
