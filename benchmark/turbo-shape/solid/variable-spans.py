"""Inspect corresponding physical Hermite spans of the two rails, excluding chart extensions."""

import argparse
import csv
import math
import os
from pathlib import Path
import runpy
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
FACES = runpy.run_path(str(HERE / "variable-face-mass.py"))
RAILS = runpy.run_path(str(HERE / "variable-rails.py"))
NATIVE = r"""
          if (lSrf == 0) {
              std::fprintf(stderr, "span %.17g %.17g %.17g %.17g %.17g %.17g\n",
                           sP13D.z, sP43D.z, sP13D.x, sP23D.x, sP33D.x, sP43D.x);
          }
"""
LOCAL = r"""
    if (a.x == 0. && a.y == 0.) {
        for (auto it = start; it != end; ++it) {
            const auto& next = *(it + 1);
            const auto dt = next.parameter_ - it->parameter_;
            std::fprintf(stderr, "span %.17g %.17g %.17g %.17g %.17g %.17g\n",
                         a.z + it->point_.x, a.z + next.point_.x, it->point_.y,
                         it->RailControl(dt).y, next.RailControl(-dt).y, next.point_.y);
        }
    }
"""


PAIRS = r"""
      if (bFoundForw && bFoundBack) {
          const auto& t = rTsectPnt.CrvDeriv();
          const auto& p = rTsectPnt.CrvPos();
          if (p.z == 0. || p.z == 6. || p.z == 20.)
              std::fprintf(stderr, "pair %.17g %.17g %.17g %.17g %.17g %.17g %.17g %.17g %.17g %.17g %.17g %.17g\n",
                       p.z,p.x,sSrf0PtForw.x,sSrf1PtForw.x,sSrf0PtBack.x,sSrf1PtBack.x,sStepPtForw.x,sStepPtBack.x,dStep,t.x,t.y,t.z);
      }
"""


def samples(args, folder, keys, batch):
    """Record offset samples before a rail reversal, omitting off-endpoint iterations."""
    difference = runpy.run_path(str(HERE / "variable-difference.py"))
    difference["build"](args.source, args.archive, folder, PAIRS)
    log = difference["TRACE"]["capture"](folder, args.smlib, batch)
    expected = iter(keys)
    rows = []
    for line in log.splitlines():
        tag, *fields = line.split()
        if tag == "id":
            seed, index = next(expected)
            if [str(index)] != fields:
                raise ValueError(line)
            continue
        values = list(map(float, fields))
        if tag != "pair" or len(values) != 12 or not all(map(math.isfinite, values)):
            raise ValueError(line)
        z, center, a, b, c, d, forward, backward, step, dx, dy, dz = values
        if (forward != (a + b) / 2. or backward != (c + d) / 2. or
                z not in (0., 6., 20.) or not step > 0.):
            raise ValueError(line)
        rows.append([f"0x{seed:X}", index, *values])
    if next(expected, None) is not None:
        raise ValueError("Incomplete native sample pairs")
    with args.samples.open("w", newline="") as stream:
        writer = csv.writer(stream, lineterminator="\n")
        writer.writerow(["seed", "id", "z", "center_x", "forward0_x", "forward1_x",
                         "backward0_x", "backward1_x", "forward_x", "backward_x",
                         "step", "dx", "dy", "dz"])
        writer.writerows(rows)


def collect(args, folder):
    src = FACES["ROOT"] / "solid/blend"
    driver = (HERE.parent / "solid-variable-compare.cc").read_text()
    before = "    const auto out     = [&]() -> Body {"
    if driver.count(before) != 1:
        raise ValueError("Review local driver")
    driver = driver.replace(before, r'std::cerr << "id " << row.id_ << "\n";' + before)
    (folder / "driver.cc").write_text(driver)
    text = (src / "variable-band.cc").read_text()
    marker = "    auto rail = Hermite(trace);"
    if text.count(marker) != 1:
        raise ValueError("Review Hermite assembly")
    (folder / "band.cc").write_text(text.replace(marker, LOCAL + marker))
    subprocess.run([os.environ.get("CXX", "clang++"), "-std=c++20", "-O3", "-DNDEBUG",
                    "-ffp-contract=off", "-DGLM_ENABLE_EXPERIMENTAL", "-DTS_SERIAL=1",
                    "-I", FACES["ROOT"], "-I", src, "-I", HERE.parent, "-isystem", args.glm,
                    "-include", "cstdio", folder / "driver.cc", folder / "band.cc", args.kernel,
                    "-o", folder / "local"], check=True)
    RAILS["build"](args, folder, NATIVE)
    keys = list(FACES["residuals"]())
    laws = {seed: list(FACES["SWEEPS"]["generate"](seed)) for seed in {s for s, _ in keys}}
    batch = [(i, laws[s][i]) for s, i in keys]
    data = FACES["SWEEPS"]["encode"](batch).encode()
    result = subprocess.run([folder / "local", "--sections"], input=data, capture_output=True, check=True)
    if result.stdout != subprocess.check_output([args.local, "--sections"], input=data):
        raise ValueError("Changed local output")
    native = RAILS["observe"](folder, args.smlib, batch)
    if args.samples:
        samples(args, folder, keys, batch)
    return keys, native, result.stderr.decode()


def read(log, keys):
    """Keep only forward spans between the physical through points."""
    result = {}
    cases = iter(keys)
    for line in log.splitlines():
        tag, *fields = line.split()
        if tag == "id":
            key = next(cases)
            if int(fields[0]) != key[1]:
                raise ValueError(line)
            result[key] = [[], []]
            continue
        row = list(map(float, fields))
        if tag != "span" or len(row) != 6 or not all(map(math.isfinite, row)):
            raise ValueError(line)
        low, high = row[:2]
        if high <= 1.e-9 or low >= 20. - 1.e-9:
            continue
        side = int(low >= 6. - 1.e-9)
        result[key][side].append(row)
    if next(cases, None) is not None:
        raise ValueError("Missing input")
    for bands in result.values():
        for band, low, high in zip(bands, (0., 6.), (6., 20.), strict=True):
            for start, end, *_ in band:
                if abs(start - low) > 1.e-9 or not start < end:
                    raise ValueError((low, start, end))
                low = end
            if abs(high - low) > 1.e-9:
                raise ValueError("Incomplete rail")
    return result


def measure(keys, original, actual, output):
    reference, local = read(original, keys), read(actual, keys)
    with output.open("w", newline="") as stream:
        writer = csv.writer(stream, lineterminator="\n")
        writer.writerow(["seed", "id", "band", "native_spans", "local_spans",
                         "native_first_handle", "local_first_handle", "native_last_handle",
                         "local_last_handle", "max_station_delta", "max_control_delta"])
        for key in keys:
            for side in (0, 1):
                a, b = reference[key][side], local[key][side]
                row = [f"0x{key[0]:X}", key[1], side, len(a), len(b),
                       a[0][3], b[0][3], a[-1][4], b[-1][4]]
                if len(a) != len(b):
                    row.extend(["", ""])
                else:
                    for group in (range(2), range(2, 6)):
                        row.append(max(abs(x[j] - y[j]) for x, y in zip(a, b) for j in group))
                writer.writerow(row)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("local", "smlib", "source", "archive", "glm", "kernel", "output"):
        parser.add_argument(name, type=Path)
    parser.add_argument("--samples", type=Path, help="Also observe the native central differences.")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as tmp:
        measure(*collect(args, Path(tmp)), args.output)
