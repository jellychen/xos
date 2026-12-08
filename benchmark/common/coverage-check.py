"""Measure native Common coverage with Clang and enforce the release coverage target."""

from __future__ import annotations

import argparse
import json
import os
from pathlib import Path
import signal
import subprocess
import sys


def llvm_tool(name: str) -> list[str]:
    """Use the Xcode LLVM tools on macOS and the compiler's LLVM tools elsewhere."""
    return ["xcrun", name] if sys.platform == "darwin" else [name]


def is_owned_function(function: dict, sources: set[Path]) -> bool:
    """Identify the function body by the file in its first coverage region."""
    # LLVM lists expansion files too. Counting those would attribute consumer functions
    # to Common whenever they happen to use one of its macros.
    regions = function["regions"]
    return bool(regions) and Path(function["filenames"][regions[0][5]]) in sources


def build_fixture(project: Path, scratch: Path, target: str) -> Path:
    """Build one named fixture and locate the instrumented executable."""
    jobs = str(min(os.cpu_count() or 1, 8))
    subprocess.run(["xmake", "build", "-j", jobs, target], cwd=project, check=True)
    name = target + (".exe" if os.name == "nt" else "")
    binary, = (scratch / "build").glob(f"*/*/*/{name}")
    return binary


def check_fatal_fixture(
    binary: Path, flag: str, scratch: Path, environment: dict[str, str]
) -> None:
    """Verify a contract violation in a child process and keep its coverage."""
    failure = subprocess.run(
        [str(binary), flag],
        cwd=scratch,
        env=environment,
        stderr=subprocess.PIPE,
        timeout=10,
    )
    aborted = failure.returncode != 0 if os.name == "nt" else failure.returncode == -signal.SIGABRT
    if not aborted or b"Check failed: false" not in failure.stderr:
        raise SystemExit(f"{flag} returned {failure.returncode}: {failure.stderr!r}")


def measure(project: Path, scratch: Path, output: Path, window_tracking: bool) -> dict:
    """Run the instrumented suite and publish reports for project-owned Common sources."""
    binary = build_fixture(project, scratch, "common_tests")
    profile_name = "common-%p%c.profraw" if sys.platform == "darwin" else "common-%p.profraw"
    environment = {**os.environ, "LLVM_PROFILE_FILE": str(scratch / profile_name)}
    subprocess.run(
        [str(binary)],
        cwd=project,
        env=environment,
        check=True,
    )

    for flag in ("--fail-check", "--fail-empty-barrier", "--fail-empty-barrier-closure"):
        check_fatal_fixture(binary, flag, scratch, environment)

    objects = []
    if window_tracking:
        window = build_fixture(project, scratch, "event_looper_window_tests")
        if sys.platform.startswith("linux"):
            launcher = project / "benchmark/common/tests/thread/linux/run-window-tracking.sh"
            command = ["sh", str(launcher), str(window)]
        else:
            command = [str(window)]
        subprocess.run(command, cwd=project, env=environment, check=True, timeout=30)
        objects.append(f"-object={window}")

    # A deliberate CHECK failure can leave a zero-byte profile without continuous profiling.
    raw = sorted(path for path in scratch.glob("common-*.profraw") if path.stat().st_size)
    if not raw:
        raise SystemExit("No coverage data was written. Configure xmake with Clang and LLVM tools.")
    profile = scratch / "common.profdata"
    subprocess.run(
        [*llvm_tool("llvm-profdata"), "merge", "-sparse", *map(str, raw), "-o", str(profile)],
        check=True,
    )

    # Include only project-owned source paths. LLVM supplies coverage for code emitted by Clang.
    common = project / "common"
    sources = sorted(
        path
        for path in common.rglob("*")
        if path.suffix in {".h", ".cc", ".mm"}
        and path.relative_to(common).parts[:2] not in {("format", "fmt"), ("json", "nlohmann")}
    )
    options = [str(binary), *objects, f"-instr-profile={profile}", "--sources", *map(str, sources)]
    output.mkdir(parents=True, exist_ok=True)
    raw_export = scratch / "llvm-coverage.json"
    reports = (
        ("report", output / "coverage.txt", []),
        ("export", raw_export, []),
        ("show", output / "coverage-detail.txt", [
            "--show-line-counts-or-regions", "--show-branches=count", "--show-instantiations=false",
        ]),
    )
    for command, target, flags in reports:
        with target.open("wb") as report:
            subprocess.run([*llvm_tool("llvm-cov"), command, *flags, *options],
                           stdout=report, check=True)

    # llvm-cov --sources filters the file summaries but still exports functions from dependencies.
    export = json.loads(raw_export.read_text(encoding="utf-8"))
    owned = set(sources)
    unit, = export["data"]
    unit["functions"] = [function for function in unit["functions"]
                         if is_owned_function(function, owned)]
    (output / "coverage.json").write_text(json.dumps(export, separators=(",", ":")), encoding="utf-8")

    # Report files that LLVM cannot measure in this binary, including inactive platform code,
    # alias headers, and templates that were never instantiated.
    mapped = {Path(file["filename"]) for file in unit["files"]}
    inventory = {
        "mapped": [path.relative_to(common).as_posix() for path in sources if path in mapped],
        "unmeasured": [path.relative_to(common).as_posix() for path in sources if path not in mapped],
    }
    (output / "coverage-inventory.json").write_text(
        json.dumps(inventory, indent=2) + "\n", encoding="utf-8"
    )
    return unit["totals"]


def main() -> int:
    """Build in a disposable workspace while keeping the requested reports."""
    parser = argparse.ArgumentParser(
        description=__doc__,
        epilog="Pass extra xmake configuration flags after --.",
    )
    parser.add_argument("--output-dir", type=Path, required=True)
    parser.add_argument(
        "--report-only", action="store_true", help="Write reports without enforcing full coverage."
    )
    parser.add_argument(
        "--window-tracking", action="store_true",
        help="Include the window tracking fixture on macOS, Windows, or Linux.",
    )
    parser.add_argument("--collect", action="store_true", help=argparse.SUPPRESS)
    parser.add_argument("xmake_flags", nargs=argparse.REMAINDER)
    args = parser.parse_args()

    script = Path(__file__).resolve()
    project = script.parents[2]
    output = args.output_dir.resolve()
    if args.collect:
        totals = measure(project, Path(os.environ["NXR_TEST_RUN_DIR"]), output, args.window_tracking)
        missed = False
        for metric in ("lines", "functions", "branches"):
            data = totals[metric]
            print(f"{metric}: {data['covered']}/{data['count']} ({data['percent']:.2f}%)")
            missed |= not data["count"] or data["covered"] != data["count"]
        return int(missed and not args.report_only)

    collect = [sys.executable, str(script), "--collect", "--output-dir", str(output)]
    if args.report_only:
        collect.append("--report-only")
    if args.window_tracking:
        collect.append("--window-tracking")
    flags = args.xmake_flags
    if flags and flags[0] == "--":
        flags = flags[1:]
    toolchain = ["--toolchain=clang"] if sys.platform.startswith("linux") else []
    return subprocess.call(
        [
            sys.executable, str(script.parent.parent / "run-clean.py"), "-y", "--common_only=y",
            "-m", "debug", *toolchain, *flags,
            # The macOS native fault shim is C and can run inside the profiler's own syscalls.
            "--cxxflags=-fprofile-instr-generate -fcoverage-mapping",
            "--mxflags=-fprofile-instr-generate -fcoverage-mapping",
            "--ldflags=-fprofile-instr-generate", "--", *collect,
        ],
        cwd=project,
    )


if __name__ == "__main__":
    sys.exit(main())
