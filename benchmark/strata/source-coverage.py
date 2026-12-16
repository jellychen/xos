"""Collect Clang source coverage for all compiled Strata library objects, including drivers."""

import argparse
import gzip
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys


HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]


def llvm(tool):
    """Use the active Xcode toolchain on macOS."""
    return ["xcrun", tool] if sys.platform == "darwin" else [tool]


def main():
    """Run this script under benchmark/run-clean.py with --strata_coverage=y."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("report", type=Path)
    parser.add_argument("--layerfs", type=Path)
    parser.add_argument("--tree-oracle", type=Path)
    parser.add_argument("--recreate-oracle", type=Path)
    parser.add_argument("--require-full", action="store_true")
    args = parser.parse_args()
    out = args.report.resolve()
    out.mkdir()
    scratch = Path(os.environ["NXR_TEST_RUN_DIR"])
    profiles = scratch / "profiles"
    profiles.mkdir()
    env = {**os.environ, "LLVM_PROFILE_FILE": str(profiles / "%m.profraw")}
    subprocess.run(["xmake", "build", "-j", "6"], cwd=ROOT, env=env, check=True)
    library, = (scratch / "build").glob("*/*/*/libstrata.a")
    binaries = library.parent
    subprocess.run(["xmake", "test", "-v", "-j", "2"], cwd=ROOT, env=env, check=True)
    env["STRATA_TEST_BACKEND"] = "default"

    def run(*command):
        """Do not count a killed child's unflushed coverage as confirmed execution."""
        subprocess.run(command, cwd=scratch, env=env, check=True, stdout=subprocess.DEVNULL)

    run(binaries / "strata_branch-stress", "1729", "128", "5")
    run(binaries / "strata_forest", "2000", "120", "12345", "retention")
    run(binaries / "strata_branch-large", "32", "32")
    run(binaries / "strata_faults", "60", "7121", "dense")
    run(binaries / "strata_retention-crash", "10", "8776")
    run(sys.executable, "-B", HERE / "daily-use.py", binaries / "strata_daily", "--days", "1")
    if args.layerfs:
        run(sys.executable, "-B", HERE / "compare-merge.py", binaries / "strata_branch-stress",
            args.layerfs.resolve(strict=True), out / "merge.csv", "--random", "6")
    if args.tree_oracle:
        run(sys.executable, "-B", HERE / "tree-stress.py", binaries / "strata_merge-tree",
            args.tree_oracle.resolve(strict=True), out / "tree.csv", "--rounds", "16",
            "--jobs", "2")
    incomplete = False
    if args.recreate_oracle:
        # Still collect the profiles of safely refused merges. Preserve the
        # incomplete status separately from byte mismatches or tool failures.
        result = subprocess.run(
            [sys.executable, "-B", HERE / "compare-recreate.py", binaries / "strata_merge-tree",
             out / "recreated", "--replay", args.recreate_oracle.resolve(strict=True)],
            cwd=scratch, env=env, check=False)
        if result.returncode == 3:
            incomplete = True
        else:
            result.check_returncode()
    profile = scratch / "all.profdata"
    subprocess.run([*llvm("llvm-profdata"), "merge", profiles, "-o", profile], check=True)
    flags = [library, "-instr-profile=" + str(profile),
             "-ignore-filename-regex=(/opt/|/usr/|/Applications/|/benchmark/|/common/|"
             "/macfuse/|/sqlite/sqlite3.c)"]
    for name, action, options in (("report.txt", "report", []), ("summary.json", "export",
                                  ["-summary-only"]), ("locations.lcov", "export", ["-format=lcov"])):
        with (out / name).open("xb") as stream, (out / "diagnostics.txt").open("ab") as log:
            subprocess.run([*llvm("llvm-cov"), action, *flags, *options], cwd=ROOT, check=True,
                           stdout=stream, stderr=log)
    with (out / "locations.lcov").open("rb") as raw, gzip.open(out / "locations.lcov.gz", "xb") as gz:
        shutil.copyfileobj(raw, gz)
    (out / "locations.lcov").unlink()
    summary, = json.loads((out / "summary.json").read_text())["data"]
    totals = summary["totals"]
    if not all(totals[key]["count"] for key in ("functions", "lines", "branches")):
        raise ValueError("empty coverage report")
    print((out / "report.txt").read_text().splitlines()[-1])
    print((out / "diagnostics.txt").read_text(), end="")
    if args.require_full and (any(totals[key]["covered"] != totals[key]["count"]
                                  for key in ("functions", "lines", "branches"))
                               or (out / "diagnostics.txt").stat().st_size):
        raise SystemExit("Full source coverage is unverified")
    if incomplete:
        raise SystemExit(3)


if __name__ == "__main__":
    main()
