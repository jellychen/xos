"""Measure SMLib DropCurve calls entering regular trials and local DropSchedule projection."""

import argparse
import csv
import hashlib
import os
from pathlib import Path
import runpy
from statistics import median
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
SCHEDULE = runpy.run_path(str(HERE / "variable-schedule.py"))
DROP = SCHEDULE["DROP"]
ROOT = DROP["ROOT"]
CLOCK = r"""
#include <chrono>
#include <cstdio>
using DropTimer = std::chrono::steady_clock;
static void reportTime(DropTimer::time_point start) {
    const auto ns=std::chrono::duration_cast<std::chrono::nanoseconds>(DropTimer::now()-start);
    std::fprintf(stderr,"elapsed %lld\n",static_cast<long long>(ns.count()));
}
"""
SCOPE = r"""
struct ProjectionScope {
    bool active=false;
    DropTimer::time_point start=DropTimer::now();
    ~ProjectionScope() { if(active)reportTime(start); }
};
"""


def build(args, folder):
    raw = (args.source / "src/SmSurfaceDropLib.cpp").read_bytes()
    if hashlib.sha256(raw).hexdigest() != DROP["SOURCE"]:
        raise ValueError("Review SMLib revision")
    native = raw.decode()
    for marker, insert in [("  SM_REF1(bCreatingUVTrimCurve) ;", "  ProjectionScope sample;"),
                           ("\n          eRetStatus = sStart.GetNextPoint",
                            "          sample.active = GetType() == SmBSplineSurface_TYPE;")]:
        if native.count(marker) != 1:
            raise ValueError(("Review timing marker", marker))
        native = native.replace(marker, "\n" + insert + "\n" + marker)
    (folder / "timer.cpp").write_text(CLOCK + SCOPE + native)
    driver = (HERE / "variable-schedule.cc").read_text()
    first = driver.index("        Detail::DropSchedule log;")
    direct = driver.index("        const auto direct =", first)
    end = driver.index("        if (bool(result)", direct)
    local = (driver[:first] + "        const auto started=DropTimer::now();\n" + driver[direct:end] +
             "        reportTime(started);\n" + driver[first:direct] + driver[end:])
    (folder / "timed.cc").write_text(CLOCK + local)
    flags = [os.environ.get("CXX", "clang++"), "-std=c++20", "-DNDEBUG", "-O3", "-ffp-contract=off"]
    subprocess.run([*flags, "-isystem", args.source / "inc", "-I", args.source / "src",
                    HERE / "variable-smlib.cc", folder / "timer.cpp", args.archive,
                    "-lz", "-o", folder / "native"], check=True)
    subprocess.run([*flags, "-DTS_SERIAL=1", "-DGLM_ENABLE_EXPERIMENTAL", "-I", HERE, "-I", ROOT,
                    "-isystem", args.glm, folder / "timed.cc", args.kernel,
                    "-Wl,-dead_strip", "-o", folder / "timed"], check=True)


def measure(path, payload, expected, count):
    run = subprocess.run([path], input=payload, capture_output=True, check=True, timeout=120)
    if run.stdout != expected:
        raise ValueError(("Timer changed output", path))
    times = [int(line.split()[1]) for line in run.stderr.splitlines() if line.startswith(b"elapsed ")]
    if len(times) != count or min(times) <= 0:
        raise ValueError(("Unexpected projection count", path, len(times), count))
    return times


def benchmark(args, folder):
    cases = list(enumerate(DROP["SWEEPS"]["generate"](0x5EED031)))[864:896]
    native_input = DROP["SWEEPS"]["encode"](cases).encode()
    native_output, logs = DROP["collect"](folder, args.smlib, cases)
    records = list(SCHEDULE["records"](logs))
    local_input = b"".join(r["payload"] + b"\n" for r in records)
    local_output = subprocess.check_output([args.local], input=local_input, timeout=120)
    SCHEDULE["compare"](args.local, 0x5EED031, native_output, logs, [])
    selected = [(i, r) for i, r in enumerate(records) if not r["invalid"]]
    groups = {"864-895": [], "885": []}
    for iteration in range(args.rounds + 1):
        jobs = [(folder / "native", native_input, native_output, len(records)),
                (folder / "timed", local_input, local_output, len(selected))]
        results = [measure(*job) for job in (jobs[::-1] if iteration % 2 else jobs)]
        if iteration == 0:
            continue
        native, local = results[::-1] if iteration % 2 else results
        for name, samples in groups.items():
            paired = [(native[i], t) for (i, r), t in zip(selected, local, strict=True)
                      if r["curve"] and (name != "885" or r["index"] == 885)]
            samples.append((len(paired), sum(a for a, _ in paired), sum(b for _, b in paired)))
    with args.output.open("w", newline="") as out:
        writer = csv.writer(out, lineterminator="\n")
        writer.writerow(["seed", "models", "round", "curves", "native_ns", "local_ns"])
        for name, samples in groups.items():
            for i, row in enumerate(samples):
                writer.writerow(["0x5EED031", name, i + 1, *row])
            count, a, b = map(median, zip(*samples))
            print(name, count, a, b, a/b)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("local", "smlib", "source", "archive", "glm", "kernel", "output"):
        parser.add_argument(name, type=Path)
    parser.add_argument("--rounds", type=int, default=9)
    args = parser.parse_args()
    if args.rounds < 1:
        parser.error("Expected at least one measured iteration")
    with tempfile.TemporaryDirectory(prefix="ts-schedule-time-") as tmp:
        folder = Path(tmp)
        SCHEDULE["build"](args, folder)
        build(args, folder)
        benchmark(args, folder)
