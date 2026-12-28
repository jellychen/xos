"""Time chain construction through area and volume on previously matched dense samples."""

import argparse
import csv
import os
from pathlib import Path
from statistics import median
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2] / "components/turbo-shape"


def instrument(args, folder, native):
    flags = [os.environ.get("CXX", "clang++"), "-std=c++20", "-O3", "-DNDEBUG", "-ffp-contract=off"]
    if native:
        text = (HERE / "variable-smlib.cc").read_text()
        start = "const auto status = Chain(context, *stock, law);"
        end = 'std::cout << " ok " << vertices.GetSize()'
        flags += ["-isystem", args.source / "inc", "-I", args.source / "src", "-I", HERE]
        libraries = [args.archive, "-lz"]
    else:
        text = (HERE.parent / "solid-variable-compare.cc").read_text()
        start = "const auto       edited ="
        end = 'Require(\n                retained.Native().Volume() == before'
        flags += ["-DGLM_ENABLE_EXPERIMENTAL", "-DTS_SERIAL=1", "-I", ROOT, "-I", HERE.parent,
                  "-isystem", args.glm]
        libraries = [args.kernel]
    if text.count(start) != 1 or text.count(end) != 1:
        raise ValueError("Review driver timing boundaries")
    probe = r'std::fprintf(stderr, "%lld\n", (long long)std::chrono::duration_cast<' \
            'std::chrono::nanoseconds>(Clock::now() - started).count());'
    if not native:
        probe = 'Require(edited && edited->Native().Area() > 0. && edited->Native().Volume() > 0., "mass");' + probe
    text = text.replace(start, "started = Clock::now(); " + start).replace(end, probe + end)
    path = folder / ("native" if native else "local")
    source = path.with_suffix(".cc")
    source.write_text("#include <chrono>\n#include <cstdio>\nusing Clock = std::chrono::steady_clock;\n"
                      "static Clock::time_point started;\n" + text)
    subprocess.run([*flags, source, *libraries, "-Wl,-dead_strip", "-o", path], check=True)
    return [path, "--dense" if native else "--projected"]


def run(args, folder):
    cases = []
    for name, anchor in (("sweeps", 885), ("holdout", 856)):
        with (HERE / f"variable-projected-{name}.csv").open() as stream:
            rows = [r for r in csv.DictReader(stream) if r["result"] == "within_tolerance"
                    and max(float(r["first"]), float(r["second"])) <= 1.e-7]
        cases.extend(rows[i * len(rows) // 31] for i in range(31))
        cases.append(next(r for r in rows if int(r["id"]) == anchor))
    if len(set(r["input"] for r in cases)) != 64:
        raise ValueError("Duplicate benchmark cases")
    data = "".join(r["input"] + "\n" for r in cases).encode()
    commands = [instrument(args, folder, native) for native in (True, False)]
    expected = [subprocess.check_output([driver, cmd[1]], input=data)
                for driver, cmd in zip((args.smlib, args.local), commands)]
    timings = []
    for i in range(10):
        row = [i, 0, 0]
        for index in ((0, 1) if i % 2 else (1, 0)):
            result = subprocess.run(commands[index], input=data, check=True, capture_output=True)
            times = list(map(int, result.stderr.splitlines()))
            if result.stdout != expected[index] or len(times) != len(cases) or min(times) <= 0:
                raise ValueError("Invalid timed replay")
            row[index + 1] = sum(times)
        if i:
            timings.append(row)
    with args.output.open("w", newline="") as stream:
        writer = csv.writer(stream, lineterminator="\n")
        writer.writerow(["round", "native_ns", "local_ns"])
        writer.writerows(timings)
    print([median(column) / len(cases) / 1000 for column in list(zip(*timings))[1:]])


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("local", "smlib", "source", "archive", "glm", "kernel", "output"):
        parser.add_argument(name, type=Path)
    with tempfile.TemporaryDirectory(prefix="ts-projected-") as directory:
        run(parser.parse_args(), Path(directory))
