"""Build instrumented Soup Doctor targets and audit every implementation with LLVM."""

import argparse
from concurrent.futures import ThreadPoolExecutor
import csv
import json
import os
import re
from pathlib import Path
import shutil
import subprocess
import sys
from tempfile import TemporaryDirectory

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
DOCTOR = ROOT / "components/turbo-shape/soup/doctor"
PROGRAMS = tuple("ts-soup-doctor-" + name for name in ("test", "paths", "assist", "stress"))
METRICS = ("functions", "instantiations", "lines", "regions", "branches")


def tool(name):
    """Locate the LLVM tool matching the selected Apple compiler."""
    if sys.platform == "darwin":
        return subprocess.check_output(["xcrun", "--find", name], text=True).strip()
    return shutil.which(name) or name


def build(args):
    """Use the project cleanup wrapper for all generated files except the requested reports."""
    disabled = ("solid", "occlusion", "scripter", "sculpter", "modifier", "lathe", "tris",
                "voxels", "boolean", "bvh", "surface", "convert", "subdivision", "uv_unfold")
    options = [
        "-y", "-m", "release", "--turbo_shape_only=y", "--common_onetbb=n",
        *("--turbo_shape_" + name + "=n" for name in disabled),
        "--turbo_shape_threads=y", "--turbo_shape_soup_assist=y",
        "--turbo_shape_tests=y", "--turbo_shape_benchmarks=y",
        "--cxxflags=-fprofile-instr-generate -fcoverage-mapping -fprofile-update=atomic",
        "--ldflags=-fprofile-instr-generate",
    ]
    command = [sys.executable, "-B", Path(__file__).resolve(), "--collect",
               "--samples", str(args.samples), "--jobs", str(args.jobs),
               "--output", args.output.resolve()]
    if args.require_100:
        command.append("--require-100")
    return subprocess.call([sys.executable, "-B", HERE.parent / "run-clean.py",
                            *options, "--", *command], cwd=ROOT)


def cases(samples):
    """Return deterministic public, stage-level, mutation and reference tests."""
    yield "test",
    yield "paths",
    yield "paths", "--policies", "10000"
    yield "assist", "500"
    for mode, count in (("degeneracies", 200), ("tangle", 64), ("damaged-chain", 101),
                        ("weave", 128), ("tubes", 100), ("cavities", 64)):
        yield "test", "--" + mode, str(count)
    for mode in ("verify", "triangles", "reject", "junctions", "junctions-triangles",
                 "hunt", "hunt-triangles", "degenerate", "degenerate-triangles"):
        yield "stress", "128", "0", "--" + mode, "1"
    # A full intact model remains the right reference for these one-shell cap families.
    for seed in (4, 8):
        yield "stress", "1000", str(seed), "--largest", "1", "10"
    for suffix in ("", "-triangles"):
        yield "stress", "2", "0", "--degenerate" + suffix, "0"
        yield "stress", "2", "8", "--peaks" + suffix, "1"
        for name in ("facets", "fidelity", "adaptive"):
            yield "stress", "8", "0", "--" + name + suffix, "1"
    for first in range(0, samples, 10000):
        yield "paths", "--mutate", str(min(10000, samples - first)), str(first)


def execute(directory, work, samples, jobs, output):
    """Collect isolated profiles in replay order, including all negative tests."""
    def run(case):
        index, (program, *arguments) = case
        profile = work / f"{index}.profraw"
        executable = directory / ("ts-soup-doctor-" + program)
        result = subprocess.run([executable, *arguments], cwd=work, text=True,
                                env={**os.environ, "LLVM_PROFILE_FILE": str(profile)},
                                stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        if result.returncode or not profile.is_file():
            print(result.stdout, file=sys.stderr)
            raise RuntimeError(f"Missing profile or failed test {result.args}")
        return profile, arguments, result.stdout

    profiles = []
    mutations = []
    with ThreadPoolExecutor(max_workers=jobs) as workers:
        for profile, arguments, log in workers.map(run, enumerate(cases(samples))):
            profiles.append(profile)
            if "--policies" in arguments:
                print(log.strip(), flush=True)
            if "--mutate" not in arguments:
                continue
            batch = [dict(part.split("=", 1) for part in line.split())
                     for line in log.splitlines() if line.startswith("strategy=")]
            if [row["strategy"] for row in batch] != ["0", "1"]:
                raise RuntimeError(f"Missing strategy results for {arguments}")
            for row in batch:
                rejected = sum(int(v) for k, v in row.items() if k.startswith("error_"))
                if (row["first"] != arguments[2] or row["count"] != arguments[1] or
                        rejected != int(row["rejected"]) or
                        int(row["accepted"]) + rejected != int(row["count"])):
                    raise RuntimeError(f"Inconsistent batch counters {row}")
            mutations.extend(batch)
            print(log.strip(), flush=True)

    with output.open("w", newline="", encoding="utf-8") as stream:
        writer = csv.DictWriter(stream, fieldnames=list(mutations[0]), lineterminator="\n")
        writer.writeheader()
        writer.writerows(mutations)
    return profiles


def write_summary(data, output):
    """Reject absent implementation files, including any disabled assistance target."""
    results = {Path(row["filename"]).relative_to(DOCTOR).as_posix(): row["summary"]
               for row in data["files"]}
    missing = {file.relative_to(DOCTOR).as_posix() for file in DOCTOR.rglob("*.cc")} - results.keys()
    if missing:
        raise RuntimeError(f"Missing implementation coverage {sorted(missing)}")
    for key in METRICS:
        for field in ("count", "covered"):
            observed = sum(row[key][field] for row in results.values())
            if not observed or observed != data["totals"][key][field]:
                raise RuntimeError(f"Inconsistent LLVM total for {key} {field}")
    results = {**dict(sorted(results.items())), "TOTAL": data["totals"]}
    with output.open("w", newline="", encoding="utf-8") as stream:
        writer = csv.writer(stream, lineterminator="\n")
        writer.writerow(["source", *(f"{key}_{what}" for key in METRICS
                                      for what in ("covered", "total", "percent"))])
        for filename, summary in results.items():
            row = [filename]
            for key in METRICS:
                metric = summary[key]
                count, covered = metric["count"], metric["covered"]
                row.extend([covered, count, f"{100 * covered / count:.4f}" if count else ""])
            writer.writerow(row)
    for key in METRICS:
        stats = data["totals"][key]
        print(f"{key:16s} {stats['covered']}/{stats['count']}  {stats['percent']:.4f}%")
    return all(data["totals"][key]["covered"] == data["totals"][key]["count"] for key in METRICS)


def missed_lines(listing, output):
    """Extract the lines LLVM marks with zero executions in the combined source view."""
    source = None
    lines = []
    for line in listing.splitlines():
        if not line.startswith(" ") and line.endswith((".cc:", ".h:")):
            source = line[:-1]
        if source and (match := re.match(r"^ *(\d+)\| *0\|(.*)", line)):
            lines.append((source, int(match[1]), match[2].strip()))
    with output.open("w", newline="", encoding="utf-8") as stream:
        writer = csv.writer(stream, lineterminator="\n")
        writer.writerow(("source", "line", "code"))
        writer.writerows(sorted(lines))


def missed_branches(data, output):
    """Record every untaken condition with its exact LLVM source coordinates."""
    rows = []
    for file in data["files"]:
        path = Path(file["filename"]).relative_to(DOCTOR).as_posix()
        # The export contains a separate record for each template instantiation.
        # Keep partial hits visible even if a different instantiation covered that outcome.
        outcomes = {}
        for start, column, end, last, yes, no, *_ in file["branches"]:
            for taken, count in (("true", yes), ("false", no)):
                key = (path, start, column, end, last, taken)
                outcomes.setdefault(key, []).append(count)
        for key, counts in outcomes.items():
            if 0 in counts:
                rows.append((*key, counts.count(0), len(counts)))
    with output.open("w", newline="", encoding="utf-8") as stream:
        writer = csv.writer(stream, lineterminator="\n")
        writer.writerow(("source", "line", "column", "end_line", "end_column", "missing_outcome",
                         "missed_instances", "total_instances"))
        writer.writerows(sorted(rows))


def report(directory, work, args):
    """Merge exact counters and retain a readable per-line and per-condition listing."""
    args.output.mkdir(exist_ok=True, parents=True)
    profiles = execute(directory, work, args.samples, args.jobs, args.output / "soup-doctor-mutations.csv")
    profile = work / "doctor.profdata"
    subprocess.run([tool("llvm-profdata"), "merge", "-sparse", *profiles, "-o", profile], check=True)
    objects = [directory / PROGRAMS[0], *("-object=" + str(directory / name) for name in PROGRAMS[1:])]
    inputs = [*objects, f"-instr-profile={profile}", "-sources", DOCTOR]
    for mode in ("export", "show"):
        command = [tool("llvm-cov"), mode, *inputs]
        if mode == "show":
            command.insert(2, "-show-branches=count")
        completed = subprocess.run(command, text=True, capture_output=True, check=True)
        if completed.stderr:
            raise RuntimeError(completed.stderr)
        if mode == "export":
            data = json.loads(completed.stdout)["data"][0]
        else:
            listing = completed.stdout.replace(str(DOCTOR) + "/", "")
            (args.output / "soup-doctor-lines.txt").write_text(listing, encoding="utf-8")
            missed_lines(listing, args.output / "soup-doctor-missing-lines.csv")
    missed_branches(data, args.output / "soup-doctor-uncovered.csv")
    complete = write_summary(data, args.output / "soup-doctor-coverage.csv")
    if args.require_100 and not complete:
        print("Strict coverage check failed. See the CSV reports for missing outcomes.", file=sys.stderr)
        return 1
    return 0


def main():
    """Collect in an isolated xmake build and fail strict mode for any uncovered outcome."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--samples", type=int, default=100000, help="Mutation seeds per strategy")
    parser.add_argument("--jobs", type=int, default=1, help="Concurrent test processes")
    parser.add_argument("--output", type=Path, required=True, help="Persistent report directory")
    parser.add_argument("--require-100", action="store_true", help="Require complete LLVM metrics")
    parser.add_argument("--collect", action="store_true", help=argparse.SUPPRESS)
    args = parser.parse_args()
    if args.jobs < 1:
        parser.error("Expected at least one test process")
    if not 1 <= args.samples <= 1000000:
        parser.error("Expected 1 to 1,000,000 samples")
    if not args.collect:
        return build(args)
    scratch = Path(os.environ["NXR_TEST_RUN_DIR"])
    subprocess.run(["xmake", "build", "-j", "6", *PROGRAMS], check=True, cwd=ROOT)
    (executable,) = (path for path in (scratch / "build").rglob(PROGRAMS[0]) if path.is_file())
    with TemporaryDirectory(dir=scratch) as folder:
        return report(executable.parent, Path(folder), args)


if __name__ == "__main__":
    sys.exit(main())
