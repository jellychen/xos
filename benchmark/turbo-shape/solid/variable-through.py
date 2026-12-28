"""Compare the full second support before and after midpoint insertion."""

import argparse
import csv
import math
import os
from pathlib import Path
import runpy
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2] / "components/turbo-shape"
SWEEPS = runpy.run_path(str(HERE / "variable-sweeps.py"))
STATIONS = runpy.run_path(str(HERE / "variable-stations.py"))


def local_stations(args, data):
    """Read actual march samples while preserving every byte of the production grid."""
    blend = ROOT / "solid/blend"
    source = (blend / "variable-trace.cc").read_text()
    marker = "        auto result = Balance(std::move(stations));"
    if source.count(marker) != 1:
        raise ValueError("Ambiguous balance marker")
    probe = r"""
        if (range_.x > law_.Space().Range().x) {
            std::fprintf(stderr, "raw %zu\n", stations.size());
            for (const auto& p : stations) {
                std::fprintf(stderr, "%.17g %.17g %.17g %.17g %.17g\n",
                             p.parameter_, p.point_.x + 6., p.point_.y, p.tangent_.x, p.tangent_.y);
            }
        }
"""
    source = source.replace("#include <cmath>", "#include <cmath>\n#include <cstdio>")
    with tempfile.TemporaryDirectory(prefix="ts-through-") as tmp:
        trace = Path(tmp) / "trace.cc"
        balanced = probe.replace("stations", "result").replace("raw %zu", "balanced %zu")
        trace.write_text(source.replace(marker, probe + marker + balanced))
        exe = trace.with_suffix("")
        subprocess.run([os.environ.get("CXX", "clang++"), "-std=c++20", "-O3", "-DNDEBUG",
                        "-DGLM_ENABLE_EXPERIMENTAL", "-DTS_SERIAL=1", "-I", ROOT, "-I", blend,
                        "-isystem", args.glm, HERE.parent / "solid-variable-compare.cc",
                        trace, args.kernel, "-o", exe], check=True)
        measured = subprocess.run([exe, "--dense"], input=data, timeout=90,
                                  capture_output=True, check=True)
    if measured.stdout != subprocess.check_output([args.local, "--dense"], input=data, timeout=90):
        raise ValueError("Observer changed the local grid")
    lines = iter(measured.stderr.decode().splitlines())

    def read(line, stage):
        tag, count = line.split()
        if tag != stage:
            raise ValueError(line)
        return [tuple(map(float, next(lines).split())) for _ in range(int(count))]

    for line in lines:
        yield read(line, "raw"), read(next(lines), "balanced")


def summary(points):
    """Include the entire extension in the count, even if its far end will be trimmed."""
    cap, = [i for i, p in enumerate(points) if abs(p[1] - 20.) <= 1.e-9]
    t, z, _ = points[cap][:3]
    u, end, radius = points[cap + 1][:3]
    if not (end > z and u > t and all(map(math.isfinite, (t, u, end, radius)))):
        raise ValueError("Invalid extension step")
    return len(points), t, u - t, end, radius


def compare(args):
    seeds = (0x5EED031, 0x5EED032)
    laws = [list(SWEEPS["generate"](seed)) for seed in seeds]
    keys = [(0, 885), (1, 856), (1, 888)]
    cases = [(i, laws[k][i]) for k, i in keys]
    data = SWEEPS["encode"](cases).encode()
    status, log = STATIONS["observe"](args, data)
    native = STATIONS["traces"](log)
    rows = []
    for (k, i), line, traces in zip(keys, status, local_stations(args, data), strict=True):
        if line.split()[:2] != [str(i), "ok"] or len(native[i]) != 2:
            raise ValueError(("Missing native chain", i))
        for stage, raw, local in zip(("raw", "balanced"), native[i][1], traces, strict=True):
            original = summary(raw)
            current = summary(local)
            if max(abs(a-b) for a, b in zip(original[1:], current[1:])) > 1.e-7:
                raise ValueError(("Through point or first step differs", i, original, current))
            # Compare ordered samples until either trace first deviates or ends.
            errors = [tuple(abs(x-y) for x, y in zip(a[:5], b, strict=True))
                      for a, b in zip(raw, local)]
            if not all(math.isfinite(x) for row in errors for x in row):
                raise ValueError(("Nonfinite station", i))
            prefix = next((j for j, row in enumerate(errors) if max(row) > 1.e-7), len(errors))
            peaks = [max(column) for column in zip(*errors, strict=True)]
            rows.append([f"0x{seeds[k]:X}", i, stage, *original, *current, prefix, *peaks])
    with args.output.open("w", newline="") as stream:
        writer = csv.writer(stream, lineterminator="\n")
        fields = ("count", "cap_parameter", "step", "z", "radius")
        columns = [f"{s}_{f}" for s in ("native", "local") for f in fields]
        writer.writerow(["seed", "id", "stage", *columns, "matching_prefix",
                         "max_parameter", "max_z", "max_radius", "max_dz", "max_dr"])
        writer.writerows(rows)
    if args.strict and any(row[3] != row[8] or row[3] != row[13] for row in rows):
        raise SystemExit("Extension samples or counts differ")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("local", "smlib", "source", "archive", "glm", "kernel", "output"):
        parser.add_argument(name, type=Path)
    parser.add_argument("--strict", action="store_true")
    compare(parser.parse_args())
