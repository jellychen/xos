"""Separate curved UV trim contributions from straight-chord integrals on residual bands."""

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
ROOT = FACES["ROOT"]


def capture(args, folder, keys):
    """Replay the same chord diagnostic used by the native tensor benchmark."""
    src = ROOT / "solid/topo"
    text = (src / "patch-mass.cc").read_text()
    replay = (HERE / "variable-caps.cc").read_text()
    helper = replay[replay.index("bool CompareChords("):replay.index("/**\n * @brief Maps")]
    start = text.index("std::optional<FaceIntegrals> ProjectedBand(")
    marker = "    return FaceIntegrals::Compute(support, *boundary, v.x, estimate, origin);"
    if text.count(marker) != 1:
        raise ValueError("Review projected band measurement")
    probe = """
    auto copy = *boundary;
    std::cerr << std::setprecision(17) << face;
    if (origin != Point{} || !CompareChords(support, copy, v.x, estimate, 0., false))
        std::abort();
    std::cerr << std::endl;
"""
    text = text[:start] + helper.replace("std::cout", "std::cerr") + text[start:]
    source = folder / "measure.cc"
    source.write_text("#include <iostream>\n#include <iomanip>\n" + text.replace(marker, probe + marker))
    exe = folder / "measure"
    subprocess.run([os.environ.get("CXX", "clang++"), "-std=c++20", "-O3", "-DNDEBUG",
                    "-ffp-contract=off", "-DGLM_ENABLE_EXPERIMENTAL", "-DTS_SERIAL=1",
                    "-I", ROOT, "-I", src, "-isystem", args.glm,
                    HERE.parent / "solid-variable-compare.cc", source, args.kernel, "-o", exe], check=True)
    laws = {seed: list(FACES["SWEEPS"]["generate"](seed)) for seed in {s for s, _ in keys}}
    data = FACES["SWEEPS"]["encode"]([(i, laws[s][i]) for s, i in keys]).encode()
    observed = subprocess.run([exe, "--sections"], input=data, capture_output=True, check=True)
    if observed.stdout != subprocess.check_output([args.local, "--sections"], input=data):
        raise ValueError("Observation changed the local solid")
    lines = iter(observed.stderr.decode().splitlines())
    for seed, index in keys:
        law = laws[seed][index]
        radii = law[3:3 + law[2]]
        if law[-1]:
            radii.reverse()
        ends = (radii[0], radii[-1])
        pair = [next(lines) if radius else None for radius in ends]
        if any([next(lines) if radius else None for radius in ends] != pair for _ in range(2)):
            raise ValueError("Inconsistent repeated measurement")
        for side, row in enumerate(pair):
            if row is None:
                yield (f"0x{seed:X}", str(index), str(side)), ("", None, None)
                continue
            tag, gap, ratio, curves, shift, area, volume = row.split()
            if int(tag) != side or not all(math.isfinite(float(x)) for x in (gap, ratio, shift, area, volume)):
                raise ValueError(row)
            yield (f"0x{seed:X}", str(index), str(side)), (float(shift), float(area), float(volume))
    if next(lines, None) is not None:
        raise ValueError("Extra measurement")


def compare(args):
    with (HERE / "variable-band-mass.csv").open(newline="") as source:
        native = {(r["seed"], r["id"], r["face"]): r for r in csv.DictReader(source)}
    with args.faces.open(newline="") as source:
        faces = {(r["seed"], r["id"], r["group"]): r for r in csv.DictReader(source)}
    keys = list(FACES["residuals"]())
    rows = []
    with tempfile.TemporaryDirectory() as tmp:
        for key, (shift, area, volume) in capture(args, Path(tmp), keys):
            band = native[key]
            group = ("first_projected", "second_projected")[int(key[2])]
            face = faces[(*key[:2], group)]
            row = dict(seed=key[0], id=key[1], face=key[2], replay=band["result"],
                       native_shift=band["max_u_shift"], local_shift=shift)
            for name, chord in (("area", area), ("volume", volume)):
                value = float(band[name])
                if value != float(face["native_" + name]):
                    raise ValueError(("Native band order", key, name))
                row[name] = float(face["delta_" + name])
                delta = band["chord_" + name + "_delta"]
                row["chord_" + name] = chord - (value + float(delta)) if delta and chord is not None else ""
            rows.append(row)
    with args.output.open("w", newline="") as stream:
        writer = csv.DictWriter(stream, fieldnames=rows[0], lineterminator="\n")
        writer.writeheader()
        writer.writerows(rows)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("local", "glm", "kernel", "faces", "output"):
        parser.add_argument(name, type=Path)
    compare(parser.parse_args())
