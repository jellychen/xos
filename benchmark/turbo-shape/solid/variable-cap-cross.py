"""Exchange spatial cap curves and uncut supports before the first surface projection."""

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
ISO = runpy.run_path(str(HERE / "variable-iso.py"))
ANCHORS = [(0x5EED032, 888), (0x5EED031, 885), (0x5EED032, 856), (0x5EED031, 721)]
PROBE = r"""
    const auto basis = [](const Basis& b) {
        std::fprintf(stderr, " %u %zu", unsigned(b.Degree()), b.Knots().size());
        for (auto t : b.Knots()) {
            std::fprintf(stderr, " %.17g", t);
        }
    };
    const auto poles = [](std::span<const glm::dvec4> controls) {
        for (auto p : controls) {
            std::fprintf(stderr, " %.17g %.17g %.17g %.17g", p.x, p.y, p.z, p.w);
        }
    };
    std::fprintf(stderr, "net 0");
    basis(space[0]);
    basis(space[1]);
    poles(support_.ControlNet()->controls_);
    basis(edge.Space());
    poles(edge.Controls());
    const auto bounds = edge.Space().Range();
    std::fprintf(stderr, "\nrun %.17g %.17g %.17g %.17g %.17g %.17g %.17g %.17g %.17g 0 0\n",
                 u.x, v.x, u.y, v.y, tolerance->x, tolerance->y,
                 bounds.x, bounds.y, kVariableApproximation);
"""


def capture(args, folder, data):
    """Require byte-identical driver output before using instrumented geometry."""
    source = ROOT / "solid/blend/variable-chart.cc"
    text = source.read_text()
    marker = "    const auto  trim = DropSchedule::Project("
    if text.count(marker) != 1:
        raise ValueError("Review cap projection marker")
    probe = folder / "chart.cc"
    probe.write_text(text.replace(marker, PROBE + marker))
    exe = folder / "local"
    subprocess.run([os.environ.get("CXX", "clang++"), "-std=c++20", "-O3", "-DNDEBUG",
                    "-ffp-contract=off", "-DGLM_ENABLE_EXPERIMENTAL", "-DTS_SERIAL=1",
                    "-include", "cstdio", "-I", ROOT, "-I", source.parent, "-isystem", args.glm,
                    HERE.parent / "solid-variable-compare.cc", probe, args.kernel,
                    "-Wl,-dead_strip", "-o", exe], check=True)
    result = subprocess.run([exe, "--projected"], input=data, capture_output=True, check=True)
    if result.stdout != subprocess.check_output([args.local, "--projected"], input=data):
        raise ValueError("Local probe changed the output")
    return result.stderr


def pairs(log):
    """Return the support domain and the edge interval with their own spline coefficients."""
    lines = iter(log.splitlines())
    for line in lines:
        if line.startswith(b"net "):
            fields = line.split()[1:]
            domain = next(lines).split()
            end = ISO["after_net"](fields, 1)
            if (fields[0] != b"0" or domain[0] != b"run" or
                    ISO["after_curve"](fields, end) != len(fields)):
                raise ValueError("Unsupported projection input")
            yield domain[1:7] + fields[:end], domain[7:10] + fields[end:]


def replay(driver, native, local, path):
    """All four pairings use the same local projector. No reference UV is supplied."""
    inputs, ids = [], []
    if len(native) != 66 or len(local) != 8:
        raise ValueError("Review anchor order")
    for j, (_, index) in enumerate(ANCHORS):
        for k, side in enumerate(("bottom", "top")):
            # 721 has two additional joint probes before the first cap.
            offset = j * 16 + (2 if index == 721 else 0)
            first = native[offset + 4 + 2 * k]
            second = native[offset + 12 + k]
            if first[1][3:] != second[1][3:] or first[1][:2] != second[1][:2]:
                raise ValueError(("Changed cap identity", index, side))
            sources = [first, local[j * 2 + k]]
            for a, support in zip(sources, ("smlib", "local")):
                for b, edge in zip(sources, ("smlib", "local")):
                    surface, curve = a[0], b[1]
                    if curve[3] != b"3" or float(curve[0]) != 0. or float(curve[1]) <= 1.:
                        raise ValueError("Unexpected cap")
                    inputs.append(b" ".join(surface[:6] + curve[:3] + surface[6:] + curve[3:]))
                    ids.append([index, side, support, edge, int(surface[8]), int(curve[4]),
                                float(curve[2]), float(second[1][2])])
    data = f"{len(inputs)} 0\n".encode() + b"\n".join(inputs) + b"\n"
    results = subprocess.check_output([driver], input=data).splitlines()
    errors = subprocess.check_output([driver, "--gaps"], input=data).splitlines()
    with path.open("w", newline="") as stream:
        writer = csv.writer(stream, lineterminator="\n")
        writer.writerow(["id", "side", "support", "edge", "u_knots", "edge_knots",
                         "initial", "native_second", "branch", "first_u", "first_v", "u_min",
                         "u_max", "normal", "lateral", "computed_second"])
        for key, line, error in zip(ids, results, errors, strict=True):
            fields = line.split()
            if fields[0] != b"flush" or error.split()[0] != b"flush":
                raise ValueError(("Changed branch", key, line))
            p = list(map(float, fields[3 + int(fields[2]):]))
            normal, lateral = map(float, error.split()[1:])
            tolerance = max(key[-2], 2. * math.sqrt(normal * normal + lateral * lateral))
            if key[2:4] == ["smlib", "smlib"] and tolerance != key[-1]:
                raise ValueError(("Second drop tolerance", key, tolerance))
            writer.writerow([*key, "flush", p[0], p[1], min(p[::4]), max(p[::4]),
                             normal, lateral, tolerance])


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("local", "iso", "smlib", "source", "archive", "glm", "kernel", "output"):
        parser.add_argument(name, type=Path)
    args = parser.parse_args()
    sweeps = ISO["DROP"]["SWEEPS"]
    cases = [(k, list(sweeps["generate"](seed))[k]) for seed, k in ANCHORS]
    with tempfile.TemporaryDirectory(prefix="ts-cross-") as tmp:
        folder = Path(tmp)
        ISO["build"](args, folder)
        _, native = ISO["DROP"]["collect"](folder, args.smlib, cases)
        local = capture(args, folder, sweeps["encode"](cases).encode())
        replay(args.iso, list(pairs(native)), list(pairs(local)), args.output)
