"""Collect paired standalone, workspace and native measurements in an isolated release build."""

import argparse
import os
from pathlib import Path
import runpy
import subprocess
import tempfile


def collect(binaries: Path, out: Path, scratch: Path):
    """Alternate layout order and keep the historical and LayerFS random generators distinct."""
    out.mkdir()
    env = {k: v for k, v in os.environ.items() if not k.startswith("STRATA_TEST_")}
    env["STRATA_TEST_BACKEND"] = "default"
    settings = {"single": {}, "shared": {"STRATA_TEST_WORKSPACES": "1"},
                "native": {"STRATA_TEST_NATIVE_ONLY": "1"}}

    def record(layout, filename, program, *args, **extras):
        """Refuse to overwrite previous samples or ignore a verifier failure."""
        with (out / filename).open("x") as output:
            subprocess.run([binaries / ("strata_" + program), *args], cwd=scratch,
                           env={**env, **settings[layout], **extras}, stdout=output, check=True)

    for trial in range(1, 7):
        order = ["single", "shared"] if trial % 2 else ["shared", "single"]
        for layout in order:
            print("Trial", trial, layout, flush=True)
            name = f"{layout}-{trial}.csv"
            record(layout, "operations-" + name, "perf", "compare")
            record(layout, "writes-" + name, "wal-perf")
            record(layout, "pairs-" + name, "wal-perf", "mixed")
            record(layout, "versions-" + name, "checkout")
        # The reference probes consume the same xorshift stream as compare mode.
        # The earlier writes-* set uses MT19937 to match archived Strata traces.
        order.insert((trial - 1) % 3, "native")
        for layout in order:
            record(layout, f"matched-{layout}-{trial}.csv", "wal-perf", "compare")
        record("native", f"pairs-native-{trial}.csv", "wal-perf", "mixed")
    # Use both orders for the longer probes. Each process performs three fresh trials.
    for run, order in enumerate((("single", "shared"), ("shared", "single")), 1):
        for layout in order:
            folder = out / f"{layout}-{run}"
            folder.mkdir()
            (folder / "perf.txt").write_bytes((out / f"operations-{layout}-{run}.csv").read_bytes())
            for name in ("bulk", "edit", "stress", "resize", "branches"):
                print("Extended", run, layout, name, flush=True)
                args = [] if name == "resize" else ["compare"]
                record(layout, folder.name + "/" + name + ".txt", name, *args)
    record("single", "parallel.csv", "workspace-perf", "6")
    for layout in ("single", "shared", "native"):
        record(layout, f"long-{layout}.csv", "wal-perf", "mixed-long")
        if layout != "native":
            record(layout, f"limited-{layout}.csv", "wal-perf", "mixed-long",
                   STRATA_TEST_BACKEND="log", STRATA_TEST_SPILL="1",
                   STRATA_TEST_LOG_ONLY="1", STRATA_TEST_SMALL_CACHE="1")


def main():
    """Resolve the release build without relying on platform-specific output paths."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    parser.add_argument("--history", type=Path, help="Archived cpu-workload directory")
    parser.add_argument("--layerfs", type=Path, help="Compare against an existing upstream checkout")
    args = parser.parse_args()
    scratch = Path(os.environ["NXR_TEST_RUN_DIR"])
    executable, = (scratch / "build").glob("*/*/release/strata_workspace-perf")
    collect(executable.parent, args.output.resolve(), scratch)
    if args.layerfs:
        release = runpy.run_path(str(Path(__file__).with_name("compare-release.py")))
        with tempfile.TemporaryDirectory(dir=scratch) as tmp:
            release["layer_samples"](args.layerfs.resolve(strict=True), args.output.resolve(), Path(tmp))
    if args.history:
        report = runpy.run_path(str(Path(__file__).with_name("report-workspaces.py")))
        report["summarize"](args.output, args.history)


if __name__ == "__main__":
    main()
