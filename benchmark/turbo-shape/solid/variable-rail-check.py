"""Check both native rail normals when a split blend fails the local surface test."""

import argparse
import csv
import math
import os
from pathlib import Path
import runpy
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
SWEEPS = runpy.run_path(str(HERE / "variable-sweeps.py"))


def observe(args, data):
    """Evaluate the one-sided derivatives without altering the regular grid output."""
    driver = (HERE / "variable-smlib.cc").read_text()
    marker = '        std::cout << " grid";'
    if driver.count(marker) != 1:
        raise ValueError("Ambiguous grid marker")
    probe = r"""
        for (unsigned i = 0; i <= 512; ++i) {
            const auto x = std::lerp(first, last, i / 512.);
            for (unsigned side = 0; side < 2; ++side) {
                SmPoint3d  p;
                SmVector3d du, dv;
                const auto y = side ? v[m - 1] : v[0];
                if (band->Evaluate1stDerivatives(SmPoint2d(x, y), true, side == 0, p, du, dv) !=
                    SM_SUCCESS) {
                    throw std::runtime_error("native rail derivatives");
                }
                const auto normal = du * dv;
                std::cerr << std::setprecision(17) << low << ' ' << side << ' ' << i << ' '
                          << x << ' ' << p.z << ' ' << normal.x << ' ' << normal.y << ' '
                          << normal.z << '\n';
            }
        }
"""
    with tempfile.TemporaryDirectory(prefix="ts-rail-") as tmp:
        source = Path(tmp) / "measure.cc"
        source.write_text(driver.replace(marker, probe + marker))
        exe = source.with_suffix("")
        subprocess.run([os.environ.get("CXX", "clang++"), "-std=c++20", "-O3", "-DNDEBUG",
                        "-ffp-contract=off", "-isystem", args.source / "inc", "-I", HERE,
                        source, args.archive, "-lz", "-o", exe], check=True)
        probe = subprocess.run([exe, "--dense"], input=data, capture_output=True,
                               check=True, timeout=60)
    original = subprocess.check_output([args.smlib, "--dense"], input=data, timeout=60)
    if probe.stdout != original or not original.startswith(b"992 ok "):
        raise ValueError("Unexpected native result")
    _, strips = SWEEPS["CHECK"]["chain_grid"](original.decode().split()[1:], SWEEPS["SHAPE"])
    if SWEEPS["winding"](strips) != (0, 0.):
        raise ValueError("Review native grid winding")
    return probe.stderr.decode().splitlines()


def check(args):
    """Compare each Jacobian cross product with the unit normal at the same rail's start."""
    case = list(SWEEPS["generate"](0x5EED032))[992]
    data = SWEEPS["encode"]([(992, case)]).encode()
    local = subprocess.check_output([args.local, "--dense"], input=data, timeout=60)
    if local.split() != [b"992", b"refused", b"1"]:
        raise ValueError("Review local surface rejection and input preservation")
    rails = {(low, side): [] for low in (0, 6) for side in (0, 1)}
    for line in observe(args, data):
        low, side, index, u, z, x, y, w = map(float, line.split())
        rail = rails[low, side]
        if index != len(rail) or not all(map(math.isfinite, (u, z, x, y, w))):
            raise ValueError(line)
        rail.append((u, z, (x, y, w)))
    rows = []
    for (low, side), rail in rails.items():
        if len(rail) != 513:
            raise ValueError("Incomplete rail")
        start = rail[0][2]
        unit = [x / math.hypot(*start) for x in start]
        signed = [sum(a*b for a, b in zip(unit, normal)) for _, _, normal in rail]
        negative = [i for i, value in enumerate(signed) if value < 0.]
        if negative != (list(range(70, 109)) if low else []):
            raise ValueError(("Changed rail orientation", low, side, negative))
        peak = signed.index(min(signed))
        rows.append([low, side, len(rail), len(negative), negative[0] if negative else "",
                     negative[-1] if negative else "", peak, *rail[peak][:2], signed[peak]])
    with args.output.open("w", newline="") as stream:
        writer = csv.writer(stream, lineterminator="\n")
        writer.writerow(["low", "side", "samples", "reversed", "first", "last",
                         "minimum_index", "u", "z", "projection"])
        writer.writerows(rows)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("local", "smlib", "source", "archive", "output"):
        parser.add_argument(name, type=Path)
    check(parser.parse_args())
