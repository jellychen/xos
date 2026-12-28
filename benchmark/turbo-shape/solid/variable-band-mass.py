"""Replay the original unclipped fillet supports and their actual UV integration loops."""

import argparse
from collections import Counter
from concurrent.futures import ThreadPoolExecutor
import csv
import math
from pathlib import Path
import runpy
import struct
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
CAPS = runpy.run_path(str(HERE / "variable-caps.py"))
BAND = r"""
    if (GetSurface()->GetType() == SmBSplineSurface_TYPE) {
        if (const auto* band = dynamic_cast<const SmBSplineSurface*>(GetSurface())) {
            auto emit = [](const auto& p) { std::fprintf(stderr, " %.17g %.17g %.17g", p.x, p.y, p.z); };
            ULONG n, m;
            double *u, *v;
            SER(band->GetKnotsPointers(n, m, u, v));
            std::fprintf(stderr, "%.17g %.17g %.17g %.17g %.17g %.17g", dTotalArea, dTotalVolume,
                         dSign, GetUVDomain().GetMin().y, dEstimatedArea, dOriginDistance);
            std::fprintf(stderr, " %u %u", unsigned(band->GetDegree(SM_SP_U)), unsigned(n));
            for (ULONG i = 0; i < n; ++i) std::fprintf(stderr, " %.17g", u[i]);
            std::fprintf(stderr, " %u %u", unsigned(band->GetDegree(SM_SP_V)), unsigned(m));
            for (ULONG j = 0; j < m; ++j) std::fprintf(stderr, " %.17g", v[j]);
            for (ULONG j = 0; j < band->GetNumberControlPoints(SM_SP_V); ++j) {
                for (ULONG i = 0; i < band->GetNumberControlPoints(SM_SP_U); ++i) {
                    SmPoint3d p;
                    double w;
                    SER(band->GetControlPoint(SM_CP_HOMOGENEOUS_RATIONAL, i, j, p, w));
                    emit(p);
                    std::fprintf(stderr, " %.17g", w);
                }
            }
"""


def measure(folder, reference, cases):
    """Replay only actual native faces. Keep invalid and refused inputs in the report."""
    status, payload = CAPS["batch"](folder, reference, cases)
    inputs = b"".join(line.split(maxsplit=2)[2] + b"\n" for line in payload.splitlines())
    local = subprocess.check_output([folder / "replay", "--bands"], input=inputs, timeout=180)
    pairs = iter(zip(payload.splitlines(), local.splitlines(), strict=True))
    rows = []
    for (index, _), line in zip(cases, status.splitlines(), strict=True):
        key, result = line.decode().split()[:2]
        if int(key) != index or result not in ("ok", "refused", "invalid-manifold"):
            raise ValueError(("Unexpected native result", key, result))
        if result != "ok":
            rows.append([index, result, "", "unpaired"] + [""] * 10)
            continue
        for side in (0, 1):
            raw, replay = next(pairs)
            area, volume = map(float, raw.split(maxsplit=2)[:2])
            if not area > 0. or not all(map(math.isfinite, (area, volume))):
                raise ValueError(("Nonfinite native measurement", index))
            a, v, gap, ratio, curves, shift, ca, cv = replay.split()
            extra = [float(gap), float(ratio), int(curves), float(shift)]
            if ca == b"refused" and cv == b"refused":
                extra.extend(["", ""])
            else:
                extra.extend([float(ca) - area, float(cv) - volume])
            if a == b"refused" and v == b"refused":
                rows.append([index, result, side, "refused", area, volume, "", "", *extra])
                continue
            a, v = float(a), float(v)
            if not all(map(math.isfinite, (a, v))):
                raise ValueError(("Nonfinite replay", index))
            same = struct.pack("dd", area, volume) == struct.pack("dd", a, v)
            delta = max(abs(a - area), abs(v - volume))
            match = "equal" if same else "within" if delta <= 1.e-7 else "different"
            rows.append([index, result, side, match, area, volume, a - area, v - volume, *extra])
    if next(pairs, None) is not None:
        raise ValueError("Unexpected native face")
    return rows


def run(args, folder):
    rows = []
    for seed in (0x5EED031, 0x5EED032):
        cases = list(enumerate(CAPS["SWEEPS"]["generate"](seed)))
        with ThreadPoolExecutor(args.jobs) as pool:
            batches = [pool.submit(measure, folder, args.smlib, cases[j:j + 32])
                       for j in range(0, len(cases), 32)]
            for batch in batches:
                rows.extend([[f"0x{seed:X}", *row] for row in batch.result()])
    with args.output.open("w", newline="") as stream:
        writer = csv.writer(stream, lineterminator="\n")
        writer.writerow(["seed", "id", "native", "face", "result", "area", "volume",
                         "area_delta", "volume_delta", "gap", "gap_ratio", "curved",
                         "max_u_shift", "chord_area_delta", "chord_volume_delta"])
        writer.writerows(rows)
    print(Counter(row[4] for row in rows))
    if args.strict and any(row[4] not in ("equal", "unpaired") for row in rows):
        raise SystemExit("Band replay differs")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("smlib", "source", "archive", "glm", "kernel", "output"):
        parser.add_argument(name, type=Path)
    parser.add_argument("--jobs", type=int, default=4)
    parser.add_argument("--strict", action="store_true")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="ts-band-mass-") as tmp:
        CAPS["build"](args, Path(tmp), BAND)
        run(args, Path(tmp))
