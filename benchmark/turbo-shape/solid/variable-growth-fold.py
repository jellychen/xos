"""Record the first rejected pole on every newly refused split sweep."""

import argparse
import csv
import os
from pathlib import Path
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2] / "components/turbo-shape"
MARK = "if (!(glm::dot(d - x * axis, radius) >= 0. && x >= previous && x <= length)) {"
PROBE = r'''
                std::fprintf(stderr, "%zu %zu %.17g %.17g %.17g %.17g\n",
                             v, i, previous, x, length, glm::dot(d - x * axis, radius));'''


def run(args, rows):
    blend = ROOT / "solid/blend"
    source = (blend / "variable-band.cc").read_text()
    if source.count(MARK) != 1:
        raise ValueError("Review the physical cap guard")
    with tempfile.TemporaryDirectory() as temp:
        folder = Path(temp)
        probe = folder / "band.cc"
        probe.write_text("#include <cstdio>\n" + source.replace(MARK, MARK + PROBE))
        exe = folder / "probe"
        subprocess.run([os.environ.get("CXX", "clang++"), "-std=c++20", "-O3", "-DNDEBUG",
                        "-DTS_SERIAL=1", "-DGLM_ENABLE_EXPERIMENTAL", "-ffp-contract=off",
                        "-I", ROOT, "-I", blend, "-I", HERE.parent, "-isystem", args.glm,
                        probe, blend / "variable.cc", blend / "variable-trace.cc",
                        HERE.parent / "solid-variable-compare.cc", args.kernel,
                        "-Wl,-dead_strip", "-o", exe], check=True)
        data = "".join(row["input"] + "\n" for _, row in rows).encode()
        result = subprocess.run([exe, "--bidirectional"], input=data, capture_output=True, check=True)
        if result.stdout != subprocess.check_output([args.local, "--bidirectional"], input=data):
            raise ValueError("Probe changed solid results")
        return result.stdout.decode().splitlines(), result.stderr.decode().splitlines()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("glm", "kernel", "local", "output"):
        parser.add_argument(name, type=Path)
    args = parser.parse_args()
    rows = []
    for seed, group in (("0x5EED031", "sweeps"), ("0x5EED032", "holdout")):
        with (HERE / f"variable-bidirectional-{group}.csv").open() as old, \
                (HERE / f"variable-growth-{group}.csv").open() as new:
            for a, b in zip(csv.DictReader(old), csv.DictReader(new), strict=True):
                if a["input"] != b["input"]:
                    raise ValueError("Changed law")
                if a["local"] == "ok" and b["local"] == "refused":
                    rows.append((seed, b))
    results, probes = run(args, rows)
    with args.output.open("w", newline="") as out:
        writer = csv.writer(out, lineterminator="\n")
        writer.writerow("seed id native native_flip native_back v i previous x length radial".split())
        for (seed, row), result, probe in zip(rows, results, probes, strict=True):
            if result.split()[:2] != [row["id"], "refused"] or len(probe.split()) != 6:
                raise ValueError((row, result, probe))
            writer.writerow([seed, row["id"], row["native"], row["native_flip"],
                             row["native_back"], *probe.split()])


if __name__ == "__main__":
    main()
