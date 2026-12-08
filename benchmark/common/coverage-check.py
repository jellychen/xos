"""Measure native Common coverage with Clang and enforce the release coverage target."""

from __future__ import annotations

import argparse
import json
import os
from pathlib import Path
import subprocess
import sys


def llvm_tool(name: str) -> list[str]:
    """Use the Xcode LLVM tools on macOS and the compiler's LLVM tools elsewhere."""
    return ["xcrun", name] if sys.platform == "darwin" else [name]


def measure(project: Path, scratch: Path, output: Path) -> dict:
    """Run the instrumented suite and publish reports for project-owned Common sources."""
    jobs = str(min(os.cpu_count() or 1, 8))
    subprocess.run(["xmake", "build", "-j", jobs, "common_tests"], cwd=project, check=True)
    binary_name = "common_tests.exe" if os.name == "nt" else "common_tests"
    binary, = (scratch / "build").glob(f"*/*/*/{binary_name}")
    profile_name = "common-%p%c.profraw" if sys.platform == "darwin" else "common-%p.profraw"
    subprocess.run(
        [str(binary)],
        cwd=project,
        env={**os.environ, "LLVM_PROFILE_FILE": str(scratch / profile_name)},
        check=True,
    )

    # A deliberate CHECK failure in a child can leave a zero-byte profile at process exit.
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
        str(path)
        for path in common.rglob("*")
        if path.suffix in {".h", ".cc", ".mm"}
        and path.relative_to(common).parts[:2] not in {("format", "fmt"), ("json", "nlohmann")}
    )
    options = [str(binary), f"-instr-profile={profile}", "--sources", *sources]
    output.mkdir(parents=True, exist_ok=True)
    for command, name in (("report", "coverage.txt"), ("export", "coverage.json")):
        with (output / name).open("wb") as report:
            subprocess.run([*llvm_tool("llvm-cov"), command, *options], stdout=report, check=True)
    return json.loads((output / "coverage.json").read_text(encoding="utf-8"))["data"][0]["totals"]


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
    parser.add_argument("--collect", action="store_true", help=argparse.SUPPRESS)
    parser.add_argument("xmake_flags", nargs=argparse.REMAINDER)
    args = parser.parse_args()

    script = Path(__file__).resolve()
    project = script.parents[2]
    output = args.output_dir.resolve()
    if args.collect:
        totals = measure(project, Path(os.environ["NXR_TEST_RUN_DIR"]), output)
        missed = False
        for metric in ("lines", "functions", "branches"):
            data = totals[metric]
            print(f"{metric}: {data['covered']}/{data['count']} ({data['percent']:.2f}%)")
            missed |= not data["count"] or data["covered"] != data["count"]
        return int(missed and not args.report_only)

    collect = [sys.executable, str(script), "--collect", "--output-dir", str(output)]
    if args.report_only:
        collect.append("--report-only")
    flags = args.xmake_flags
    if flags and flags[0] == "--":
        flags = flags[1:]
    toolchain = ["--toolchain=clang"] if sys.platform.startswith("linux") else []
    return subprocess.call(
        [
            sys.executable, str(script.parent.parent / "run-clean.py"), "-y", "--common_only=y",
            "-m", "debug", *toolchain, *flags,
            "--cxflags=-fprofile-instr-generate -fcoverage-mapping",
            "--mxflags=-fprofile-instr-generate -fcoverage-mapping",
            "--ldflags=-fprofile-instr-generate", "--", *collect,
        ],
        cwd=project,
    )


if __name__ == "__main__":
    sys.exit(main())
