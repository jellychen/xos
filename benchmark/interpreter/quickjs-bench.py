"""Compare the bundled engine with an unmodified QuickJS-NG v0.15.1 source tree."""

from __future__ import annotations

import argparse
import csv
import hashlib
import json
import math
import shutil
import statistics
import subprocess
import sys
import tempfile
from pathlib import Path


BUNDLED = Path(__file__).resolve().parents[2] / "components/interpreter/quickjs/upstream"


def build(source: Path, output: Path, generational: bool = False) -> Path:
    """Build the release CLI and both upstream test drivers with the same configuration."""
    configure = ["cmake", "-S", source, "-B", output, "-DCMAKE_BUILD_TYPE=Release"]
    if generational:
        configure.append("-DCMAKE_C_FLAGS=-DXOS_QUICKJS_GENERATIONAL_GC")
    subprocess.run(configure, check=True)
    subprocess.run(["cmake", "--build", output, "--config", "Release", "--parallel", "4",
                    "--target", "qjs_exe", "run-test262", "api-test"], check=True)
    suffix = ".exe" if sys.platform == "win32" else ""
    directory = output / "Release" if (output / "Release").is_dir() else output
    subprocess.run([directory / ("api-test" + suffix)], cwd=source, check=True, timeout=120)
    subprocess.run([directory / ("run-test262" + suffix), "-c", "tests.conf"],
                   cwd=source, check=True, timeout=180)
    return directory / ("qjs" + suffix)


def measure(binary: Path, suite: Path, work: Path) -> dict[str, float]:
    """Read the complete result file from an isolated directory with no prior timings."""
    work.mkdir()
    output = subprocess.check_output([binary, suite], cwd=work, timeout=300)
    if b"out of order error" in output:
        raise ValueError("The upstream sort benchmark reported an incorrect result")
    data = json.loads((work / "microbench-new.txt").read_text(encoding="utf-8"))
    if len(data) != 57 or not all(math.isfinite(ns) and ns > 0 for ns in data.values()):
        raise ValueError("Expected all 57 default v0.15.1 benchmarks including both BigInt sizes")
    return data


def measure_collections(executables: list[Path], report: Path, rounds: int) -> None:
    """Check live references and time each collection phase in fresh processes."""
    fixture = Path(__file__).with_name("quickjs-gc.js").resolve()
    output = report.with_name(report.stem + "-allocations.csv")
    with output.open("w", encoding="utf-8", newline="") as stream:
        writer = csv.writer(stream)
        writer.writerow(["retained", "round", "generational", "cycles_ms", "short_ms", "full_12_ms"])
        for retained in (1, 60000):
            samples = [[], []]
            for index in range(rounds):
                for engine in (index % 2, 1 - index % 2):
                    data = subprocess.check_output(
                        [executables[engine], fixture, str(retained)], timeout=60, text=True
                    )
                    row = json.loads(data)
                    writer.writerow([retained, index + 1, engine, row["cycles"], row["short"], row["full"]])
                    samples[engine].append(row)
            for phase in ("cycles", "short", "full"):
                old, new = [statistics.median(row[phase] for row in runs) for runs in samples]
                print(f"{retained} retained, {phase}: {old:.3f} -> {new:.3f} ms")


def write_report(samples: list[list[dict[str, float]]], labels: tuple[str, str],
                 report: Path, target: float) -> bool:
    """Publish every case and its raw timings, including ties and regressions."""
    rounds = len(samples[0])
    ratios = []
    with report.open("w", encoding="utf-8", newline="") as output:
        writer = csv.writer(output)
        columns = [f"{name}_{i + 1}_ns" for name in labels for i in range(rounds)]
        writer.writerow(["case", *(name + "_ns" for name in labels), "speedup", "target_met", *columns])
        for case in samples[0][0]:
            baseline, current = [[row[case] for row in runs] for runs in samples]
            old, new = statistics.median(baseline), statistics.median(current)
            ratio = old / new
            ratios.append(ratio)
            writer.writerow([case, old, new, f"{ratio:.5f}", int(ratio >= target), *baseline, *current])
            print(f"{case:25} {old:9.2f} -> {new:9.2f} ns  {ratio:7.3f}x")
    passed = sum(x >= target for x in ratios)
    wins = sum(x > 1 for x in ratios)
    losses = sum(x < 1 for x in ratios)
    print(f"{wins} faster, {losses} slower, {len(ratios) - wins - losses} tied.")
    print(f"Geometric mean {statistics.geometric_mean(ratios):.3f}x. "
          f"{passed}/{len(ratios)} reached {target:g}x. Report {report}")
    return passed == len(ratios)


def compare(source: Path, work: Path, rounds: int, report: Path, target: float,
            compare_gc: bool) -> bool:
    """Rotate execution order and compare per-case medians without dropping regressions."""
    suite = source / "tests/microbench.js"
    candidate = work / "source"
    shutil.copytree(source, candidate, ignore=shutil.ignore_patterns(".git", "build", "build-*"))
    for path in BUNDLED.iterdir():
        if path.suffix in {".c", ".h"}:
            shutil.copyfile(path, candidate / path.name)
    labels = ["stock", "default"]
    executables = [build(source, work / labels[0]), build(candidate, work / labels[1])]
    if compare_gc:
        labels.append("generational")
        executables.append(build(candidate, work / labels[2], generational=True))

    samples = [[] for _ in executables]
    for index in range(rounds):
        for offset in range(len(executables)):
            engine = (index + offset) % len(executables)
            print(f"Round {index + 1}/{rounds} {executables[engine]}", flush=True)
            result = measure(executables[engine], suite, work / f"run-{index}-{engine}")
            if samples[0] and result.keys() != samples[0][0].keys():
                raise ValueError("Different benchmark case names across runs")
            samples[engine].append(result)

    passed = write_report(samples[:2], (labels[0], labels[1]), report, target)
    if compare_gc:
        young = report.with_name(report.stem + "-generational.csv")
        toggled = report.with_name(report.stem + "-gc.csv")
        write_report([samples[0], samples[2]], (labels[0], labels[2]), young, target)
        write_report(samples[1:], (labels[1], labels[2]), toggled, 1.0)
        measure_collections(executables[1:], report, rounds)
    return passed


def main() -> int:
    """Use the 10x goal as an optional exit-status gate independent of correctness checks."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path, help="Clean extracted quickjs-ng/quickjs v0.15.1")
    parser.add_argument("--rounds", type=int, default=3)
    parser.add_argument("--report", type=Path, default=Path("quickjs-bench.csv"))
    parser.add_argument("--compare-gc", action="store_true",
                        help="Also measure the bundled engine with generational collection enabled")
    parser.add_argument("--require-10x", action="store_true", help="Require 10x on every default engine case against stock")
    args = parser.parse_args()
    if args.rounds < 1:
        parser.error("--rounds must be positive")
    source = args.source.resolve()
    if (source / "quickjs.h").read_text(encoding="utf-8") != (BUNDLED / "quickjs.h").read_text(encoding="utf-8"):
        parser.error("The baseline header must match bundled QuickJS-NG v0.15.1")
    originals = {
        "quickjs.c": "ce9a95d3c011f255c1facb7d4361c71209e71ba58d84acd3281a755d0686a285",
        "tests/microbench.js": "8745b6b1d616153ba1f0a19349ee37e6d83804af25062d0ee7451f6d6edaad6c",
    }
    for name, digest in originals.items():
        data = (source / name).read_bytes().replace(b"\r\n", b"\n")
        if hashlib.sha256(data).hexdigest() != digest:
            parser.error(f"Expected the unmodified v0.15.1 {name}")
    with tempfile.TemporaryDirectory(prefix="quickjs-bench-") as folder:
        passed = compare(source, Path(folder), args.rounds, args.report, 10.0, args.compare_gc)
    return int(args.require_10x and not passed)


if __name__ == "__main__":
    sys.exit(main())
