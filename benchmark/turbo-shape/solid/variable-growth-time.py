"""Check full station equality before timing a single-entry retry cache."""

import argparse
import csv
import hashlib
import os
from pathlib import Path
import resource
import runpy
import statistics
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2] / "components/turbo-shape"
SWEEP = runpy.run_path(str(HERE / "variable-sweeps.py"))
CACHE = """                            if (trialStep == step) {
                                break;
                            }
"""
MARK = "                            step = trialStep;\n                            q    = Trial("
DUMP = """
            if (dump) {
                for (const auto& station : trace) {
                    Bits(station.parameter_);
                    Bits(station.point_.x);
                    Bits(station.point_.y);
                    Bits(station.tangent_.x);
                    Bits(station.tangent_.y);
                    Bits(station.opposite_);
                }
            }
"""


def build(folder, args):
    blend = ROOT / "solid/blend"
    trace = (blend / "variable-trace.cc").read_text().replace(CACHE + MARK, MARK)
    if trace.count(MARK) != 1:
        raise ValueError("Review retry implementation")
    driver = (HERE.parent / "solid-variable-compare.cc").read_text()
    first = driver.index("int Rails(bool widths = false, bool capStep = false)")
    last = driver.index("if (widths)", first)
    end = driver.index("std::cout << '\\n';", driver.index("if (trace.size() > 1)", last))
    function = driver[first:last].replace("true, range, frame, widths, capStep);", "true, range, frame, true);")
    if function.count("frame, true);") != 1:
        raise ValueError("Review split chart")
    function = function.replace("int Rails(bool widths = false, bool capStep = false)", "int Rails(bool dump)")
    source = driver[:driver.index("void Closed(")] + "\n" + function
    source += "std::cout << row.id_ << ' ' << edge << ' ' << trace.size();" + DUMP + driver[end:]
    source = source[:source.index("/**", source.index("int Rails(bool"))]
    source += "\n}\nint main(int argc, char**) { return Rails(argc == 2); }\n"
    (folder / "driver.cc").write_text(source)
    for mode, body in (("repeat", trace), ("reuse", trace.replace(MARK, CACHE + MARK))):
        (folder / "trace.cc").write_text(body)
        subprocess.run([os.environ.get("CXX", "clang++"), "-std=c++20", "-O3", "-DNDEBUG",
                        "-ffp-contract=off", "-DTS_SERIAL=1", "-DGLM_ENABLE_EXPERIMENTAL",
                        "-I", ROOT, "-I", blend, "-I", HERE.parent, "-isystem", args.glm,
                        folder / "driver.cc", folder / "trace.cc", args.kernel,
                        "-Wl,-dead_strip", "-o", folder / mode], check=True)


def cpu():
    usage = resource.getrusage(resource.RUSAGE_CHILDREN)
    return usage.ru_utime + usage.ru_stime


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("glm", "kernel", "output"):
        parser.add_argument(name, type=Path)
    args = parser.parse_args()
    data = "".join(SWEEP["encode"](enumerate(SWEEP["generate"](seed)))
                   for seed in (0x5EED031, 0x5EED032)).encode()
    with tempfile.TemporaryDirectory() as tmp:
        folder = Path(tmp)
        build(folder, args)
        modes = ("repeat", "reuse")
        baseline, reuse = [subprocess.check_output([folder / mode, "--dump"], input=data)
                           for mode in modes]
        lines = baseline.splitlines()
        if baseline != reuse or len(lines) != 4096:
            raise ValueError("Station differences")
        count = sum(int(line.split(maxsplit=3)[2]) for line in lines)
        print(count, hashlib.sha256(baseline).hexdigest(), flush=True)
        results = []
        for i in range(8):
            row = {"run": i+1}
            for mode in modes[::1 if i % 2 == 0 else -1]:
                start = cpu()
                subprocess.run([folder / mode], input=data, stdout=subprocess.DEVNULL, check=True)
                row[mode] = round(1000. * (cpu() - start), 3)
            results.append(row)
        with args.output.open("w", newline="") as stream:
            writer = csv.DictWriter(stream, fieldnames=results[0], lineterminator="\n")
            writer.writeheader()
            writer.writerows(results)
        print({mode: statistics.median(row[mode] for row in results) for mode in modes})


if __name__ == "__main__":
    main()
