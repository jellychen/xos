"""Measure Service line, function, and branch coverage for the current native target."""

from __future__ import annotations

import argparse
import json
import os
from pathlib import Path
import subprocess
import sys


def llvm_tool(name: str) -> list[str]:
    """Select the LLVM tools that accompany the platform compiler."""
    return ["xcrun", name] if sys.platform == "darwin" else [name]


def check_thread_imports(build: Path) -> None:
    """Reject thread creation imports in the library itself, excluding the test fixture."""
    archive, = build.glob("*/*/*/libxos_service.a")
    undefined = subprocess.check_output([*llvm_tool("nm"), "-u", str(archive)], text=True)
    thread_apis = {"pthread_create", "thrd_create"}
    for line in undefined.splitlines():
        fields = line.split()
        if len(fields) == 2 and fields[0] == "U" and fields[1].lstrip("_") in thread_apis:
            raise SystemExit(f"Service unexpectedly imports {fields[1]}")


def collect(project: Path, output: Path) -> dict:
    """Run the wire suite and retain reports for compiled Service sources."""
    scratch = Path(os.environ["NXR_TEST_RUN_DIR"])
    environment = {**os.environ, "LLVM_PROFILE_FILE": str(scratch / "service-%p.profraw")}
    subprocess.run(
        ["xmake", "test", "-g", "service-release"], cwd=project, env=environment, check=True,
    )
    build = scratch / "build"
    check_thread_imports(build)
    objects = sorted(build.glob("*/*/*/service*_tests"))
    if sys.platform == "darwin":
        fixture, = (binary for binary in objects if binary.name == "service_tests")
        subprocess.run(
            [sys.executable, str(project / "benchmark/service/service-tests.py"), str(fixture), "ssh"],
            cwd=project, env=environment, check=True,
        )
    profiles = sorted(path for path in scratch.glob("service-*.profraw") if path.stat().st_size)
    if not objects or not profiles:
        raise SystemExit("The service wire tests produced no binaries or LLVM coverage profiles.")
    profile = scratch / "service.profdata"
    subprocess.run(
        [*llvm_tool("llvm-profdata"), "merge", *map(str, profiles), "-o", str(profile)],
        check=True,
    )

    service = project / "components/service"
    sources = sorted(path for path in service.rglob("*") if path.suffix in {".h", ".cc"})
    options = [
        str(objects[0]), *[f"-object={binary}" for binary in objects[1:]],
        f"-instr-profile={profile}", "--sources", *map(str, sources),
    ]
    output.mkdir(parents=True, exist_ok=True)
    for command, filename, flags in (
        ("report", "coverage.txt", []),
        ("export", "coverage.json", ["--summary-only"]),
        ("show", "coverage-detail.txt", ["--show-branches=count", "--show-instantiations=false"]),
    ):
        with (output / filename).open("wb") as report:
            subprocess.run([*llvm_tool("llvm-cov"), command, *flags, *options],
                           stdout=report, check=True)
    unit, = json.loads((output / "coverage.json").read_text(encoding="utf-8"))["data"]
    measured = {Path(entry["filename"]) for entry in unit["files"]}
    inventory = {
        "measured": [path.relative_to(service).as_posix() for path in sources if path in measured],
        "unmeasured": [path.relative_to(service).as_posix() for path in sources if path not in measured],
    }
    (output / "coverage-inventory.json").write_text(
        json.dumps(inventory, indent=2) + "\n", encoding="utf-8",
    )
    return unit["totals"]


def main() -> int:
    """Check for complete coverage unless the caller requests a baseline report."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output-dir", type=Path, required=True)
    parser.add_argument("--report-only", action="store_true")
    args = parser.parse_args()
    script = Path(__file__).resolve()
    project = script.parents[2]
    output = args.output_dir.resolve()
    if "NXR_TEST_RUN_DIR" not in os.environ:
        if sys.platform != "darwin" and not sys.platform.startswith("linux"):
            parser.error("run coverage collection with Clang on macOS or Linux")
        toolchain = ["--toolchain=clang"] if sys.platform.startswith("linux") else []
        return subprocess.call(
            [
                sys.executable, str(script.parent.parent / "run-clean.py"), "--service_only=y",
                "-m", "debug", *toolchain, "--cxflags=-fprofile-instr-generate -fcoverage-mapping",
                "--ldflags=-fprofile-instr-generate", "--", sys.executable, str(script),
                "--output-dir", str(output), *(["--report-only"] if args.report_only else []),
            ],
            cwd=project,
        )
    totals = collect(project, output)
    complete = True
    for metric in ("lines", "functions", "branches"):
        data = totals[metric]
        print(f"{metric}: {data['covered']}/{data['count']} ({data['percent']:.2f}%)")
        complete &= data["count"] > 0 and data["count"] == data["covered"]
    return int(not complete and not args.report_only)


if __name__ == "__main__":
    sys.exit(main())
