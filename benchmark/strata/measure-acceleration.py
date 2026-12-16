"""Run inside benchmark/run-clean.py with a new results directory as the argument."""

import csv
import os
from pathlib import Path
import statistics
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
TEMP = Path(os.environ["NXR_TEST_RUN_DIR"])
WORKLOAD = sys.argv[2:] == ["--workload"]
OUT = Path(sys.argv[1]).resolve()
OUT.mkdir()
MODES = {
    "portable": ["--strata_simd=n"],
    "crc": ["--strata_neon=n", "--strata_sse2=n", "--strata_avx2=n"],
    "auto": [],
}


ORDERS = [
    ("auto", "crc", "portable"), ("portable", "crc", "auto"),
    ("crc", "portable", "auto"), ("auto", "portable", "crc"),
    ("portable", "auto", "crc"), ("crc", "auto", "portable"),
]


def build(mode, flags):
    """Keep objects and local settings separate and under run-clean's temporary root."""
    directory = TEMP / mode
    env = dict(os.environ, XMAKE_CONFIGDIR=str(directory / "config"))
    config = [
        "xmake", "f", "--strata_only=y", "--strata_unsafe_bench=n", "-m", "release",
        "--ccache=n", "--builddir=" + str(directory / "build"), *flags,
    ]
    subprocess.run(config, cwd=ROOT, env=env, check=True)
    targets = ["strata_packed", "strata_acceleration", "strata_compression"]
    if WORKLOAD:
        targets = ["strata_perf", "strata_checkout", "strata_wal-perf"]
    subprocess.run(["xmake", "build", "-j", "6", *targets], cwd=ROOT, env=env, check=True)
    return next((directory / "build").rglob("release/" + targets[0])).parent


def run(cmd, output=None):
    """Run against private volumes, retaining only the requested output."""
    env = dict(os.environ, STRATA_TEST_BACKEND="default")
    subprocess.run(cmd, env=env, cwd=TEMP, stdout=output, check=True)


def exchange(bins):
    """Each reader clones each volume, checks three historical images and rolls back."""
    for mode, folder in bins.items():
        run([folder / "strata_packed", "--emit-zstd", TEMP / ("fixture-" + mode)])
    for reader, folder in bins.items():
        for writer in bins:
            print(f"reader={reader} writer={writer}", flush=True)
            run([folder / "strata_packed", "--read", TEMP / ("fixture-" + writer)])


def collect(bins):
    """Use all six orderings to balance the three builds in each position."""
    for test, option in [("acceleration", "--time"), ("compression", "--timed")]:
        for index, order in enumerate(ORDERS, 1):
            for mode in order:
                print(f"test={test} round={index} mode={mode}", flush=True)
                if test == "acceleration" and mode == "auto":
                    with (OUT / f"baseline-{index}.csv").open("w") as stream:
                        run([bins[mode] / "strata_acceleration", "--baseline"], stream)
                with (OUT / f"{test}-{mode}-{index}.csv").open("w") as stream:
                    run([bins[mode] / ("strata_" + test), option], stream)


def summarize(test):
    """Reject mismatched outputs and calculate medians before computing ratios."""
    groups = {}
    expected = {}
    for mode in MODES:
        for index in range(1, 7):
            with (OUT / f"{test}-{mode}-{index}.csv").open() as handle:
                for row in csv.DictReader(handle):
                    if test == "compression":
                        key = row["pattern"]
                        if row.pop("verified") != "pass":
                            raise ValueError(row)
                        write = float(row.pop("write_s"))
                        sync = float(row.pop("flush_s"))
                        read = float(row.pop("read_s"))
                        times = {"write_flush_s": write + sync, "read_s": read, "total_s": write + sync + read}
                    else:
                        key = row["operation"] + "-" + row["bytes"]
                        times = {"ns_per_call": float(row.pop("ns_per_call"))}
                    if expected.setdefault(key, row) != row:
                        raise ValueError((expected[key], row))
                    for name, time in times.items():
                        groups.setdefault((key, name), {}).setdefault(mode, []).append(time)
    if len(groups) != 12:
        raise ValueError(groups.keys())
    with (OUT / f"{test}.csv").open("w", newline="") as handle:
        writer = csv.writer(handle, lineterminator="\n")
        writer.writerow(["case", "unit", *MODES, "auto_vs_portable", "auto_vs_crc"])
        for (key, name), measurements in groups.items():
            if any(len(measurements[mode]) != 6 for mode in MODES):
                raise ValueError((key, measurements))
            medians = [statistics.median(measurements[mode]) for mode in MODES]
            ratios = [round(value / medians[-1], 4) for value in medians[:-1]]
            writer.writerow([key, name, *(round(n, 8) for n in medians), *ratios])


def workloads(bins):
    """Use the fixed operation trace, the multi-file trace and the version selector test."""
    tests = [
        ("operations", "perf", ["compare"]),
        ("writes", "wal-perf", []),
        ("pairs", "wal-perf", ["mixed"]),
        ("versions", "checkout", []),
    ]
    for index, order in enumerate(ORDERS, 1):
        for mode in order:
            print(f"workload round={index} mode={mode}", flush=True)
            for name, target, args in tests:
                with (OUT / f"{name}-{mode}-{index}.csv").open("w") as stream:
                    run([bins[mode] / ("strata_" + target), *args], stream)


def summarize_workloads():
    """Measure the fixed trace in milliseconds by summing counts divided by rates."""
    units = {
        "create": 128, "stat": 4096, "readdir-128": 128, "rename": 128, "unlink": 128,
        "modify-1B": 128, "append-4K": 128, "seq-W MiB/s": 8, "seq-R MiB/s": 256,
        "rand-W 4K": 128, "rand-R 4K": 4096, "truncate": 128, "clear": 1, "reclaim": 1,
        "hot-read-file": 10000,
    }
    groups = {}

    def add(name, mode, value):
        groups.setdefault(name, {}).setdefault(mode, []).append(float(value))

    for mode in MODES:
        for index in range(1, 7):
            elapsed = {}
            for test in ("operations", "writes", "pairs", "versions"):
                with (OUT / f"{test}-{mode}-{index}.csv").open() as source:
                    delimiter = " " if test == "versions" else ","
                    for row in csv.DictReader(source, delimiter=delimiter):
                        if test == "versions":
                            for metric in ("capture-us", "rollback-us", "rollover-us"):
                                add(f"{metric}-{row['names']}", mode, row[metric])
                        elif test == "operations":
                            rate = float(row["strata_full"])
                            name = row["operation"]
                            add(name, mode, rate)
                            durations = elapsed.setdefault(row["trial"], {})
                            durations[name] = 1000 * units[name] / rate
                        elif test == "writes":
                            key = f"write-{row['files']}-{row['writes']}"
                            add(key, mode, row["through_flush_ops_s"])
                            add("front-" + key, mode, row["foreground_ops_s"])
                        else:
                            key = f"pair-{row['state']}-{row['files']}-{row['pairs']}"
                            add(key, mode, row["full_pairs_s"])
                            add("front-" + key, mode, row["front_pairs_s"])
            for durations in elapsed.values():
                if durations.keys() != units.keys():
                    raise ValueError(durations)
                add("trace-ms", mode, sum(durations.values()))
    with (OUT / "workload.csv").open("w", newline="") as handle:
        writer = csv.writer(handle, lineterminator="\n")
        writer.writerow(["case", "samples", *MODES, "auto_vs_portable", "auto_vs_crc"])
        for key, group in groups.items():
            lower = "-us-" in key or key == "trace-ms"
            samples = 42 if "-us-" in key else 18
            if any(len(group[m]) != samples for m in MODES):
                raise ValueError((key, group))
            median = [statistics.median(group[m]) for m in MODES]
            ratios = [(x / median[-1] if lower else median[-1] / x) for x in median[:-1]]
            writer.writerow([key, samples, *(round(x, 5) for x in median + ratios)])


if __name__ == "__main__":
    binaries = {mode: build(mode, flags) for mode, flags in MODES.items()}
    if WORKLOAD:
        workloads(binaries)
        summarize_workloads()
    else:
        exchange(binaries)
        collect(binaries)
        summarize("acceleration")
        summarize("compression")
