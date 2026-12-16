"""Rebuild LayerFS probes once, then run serial release comparisons in a disposable build."""

import argparse
from collections import defaultdict
from contextlib import redirect_stdout
import csv
import math
import os
from pathlib import Path
import runpy
import statistics
import subprocess
import sys
import tempfile


HERE = Path(__file__).resolve().parent
CLIENT = runpy.run_path(str(HERE / "compare-layerfs.py"))
DEFAULTS = runpy.run_path(str(HERE / "compare-defaults.py"))
BRANCHES = ("fork", "get", "list", "merge", "publish", "remove")
TREE_RATE = runpy.run_path(str(HERE / "compare-merge-rate.py"))
WIDE = runpy.run_path(str(HERE / "compare-wide.py"))


def layer_samples(checkout, root, scratch):
    """Keep upstream defaults and the equal-cache control in separate, fresh stores."""
    environment = {**os.environ, "CARGO_TARGET_DIR": str(scratch / "build"),
                   "LAYERFS_CALLER": "strata-test", "TMPDIR": str(scratch)}
    environment.pop("STRATA_TEST_MIXED_LONG", None)
    environment.pop("STRATA_LAYER_DEFAULTS", None)
    libraries = CLIENT["build"](checkout, environment)

    def run(destination, reports, env, probes):
        """Preserve all three measurements and concurrent test output."""
        records = []
        with reports.open("x") as log, redirect_stdout(log):
            for name in probes:
                CLIENT["probe"]("layerfs-" + name, checkout, scratch, libraries, env, 1, records)
        with destination.open("x", newline="") as output:
            writer = csv.writer(output, lineterminator="\n")
            writer.writerow(("probe", "group", "trial", "operation", "rate"))
            writer.writerows(records)

    for tag in DEFAULTS["LAYERS"]:
        print("Measuring", tag, flush=True)
        output = root / tag
        output.mkdir()
        current = environment.copy()
        if tag == "layer-default":
            current["STRATA_LAYER_DEFAULTS"] = "1"
        run(output / "layer.csv", output / "layer-stress.txt", current,
            ("vfs", "stress", "bulk", "multi", "mixed"))
        run(output / "long.csv", output / "long-stress.txt",
            {**current, "STRATA_TEST_MIXED_LONG": "1"}, ("mixed",))
        if tag == "layer-default":
            # Reuse the checked mixed workload executable with a fresh workspace per trial.
            with tempfile.TemporaryDirectory(dir=scratch) as temp, (output / "wide.txt").open("x") as log:
                subprocess.run([scratch / "layerfs-mixed", "wide"], cwd=temp, stdout=log,
                               env={**current, "TMPDIR": temp}, check=True)
    run(root / "branches-layer.csv", root / "branches-layer.txt", environment, ("branch",))


def strata_samples(binaries, root, scratch, *, include_wal=True):
    """Collect foreground, flush-inclusive and native rates from the same executable."""
    for mode in (("default", "per-request") if include_wal else ("default",)):
        print("Measuring Strata", mode, flush=True)
        output = root / mode
        output.mkdir()
        env = {**os.environ, "STRATA_TEST_BACKEND": "default" if mode == "default" else "default-wal"}
        env.pop("STRATA_TEST_LEGACY", None)

        def run(path, name, *args):
            """Use a fresh process and check every return code."""
            with path.open("x") as stream:
                subprocess.run([binaries / ("strata_" + name), *args], cwd=scratch, env=env,
                               stdout=stream, check=True)

        for name in ("perf", "bulk", "edit", "stress"):
            run(output / (name + ".txt"), name, "compare")
        run(output / "resize.txt", "resize")
        for label, argument in (("multi", "compare"), ("mixed", "mixed"), ("long", "mixed-long")):
            run(output / (label + ".csv"), "wal-perf", argument)
        if mode == "default":
            run(root / "branches-aligned.csv", "branches", "compare")
            run(output / "wide.csv", "wal-perf", "wide")


def rows(path):
    """Load a small CSV after its producer has finished."""
    with path.open(newline="") as stream:
        return list(csv.DictReader(stream))


def evaluate(root, tree_failures=(), *, include_wal=True):
    """Fail on a partial matrix, a missed foreground target or any non-smaller host allocation."""
    DEFAULTS["report"](root, include_wal=include_wal)
    rates = rows(root / "comparison.csv")
    if len(rates) != 39:
        raise ValueError("incomplete foreground matrix")
    failures = [f"{r['suite']}/{r['operation']}" for r in rates
                if float(r["strata_front"]) < 3 * float(r["layerfs"])]
    failures.extend(tree_failures)
    failures.extend(WIDE["report"](root / "layer-default/wide.txt", root / "default/wide.csv",
                                   root / "wide-comparison.csv"))
    samples = defaultdict(list)
    for provider, field in (("layer", "rate"), ("aligned", "ops_s")):
        for row in rows(root / f"branches-{provider}.csv"):
            samples[provider, row["operation"]].append(float(row[field]))
    with (root / "branch-comparison.csv").open("w", newline="") as output:
        writer = csv.writer(output, lineterminator="\n")
        writer.writerow(("operation", "strata_ops", "layerfs_ops", "ratio"))
        for name in BRANCHES:
            local, other = [statistics.median(DEFAULTS["trials"](samples, provider, name))
                            for provider in ("aligned", "layer")]
            writer.writerow((name, local, other, round(local / other, 6)))
            if local < 3 * other:
                failures.append(f"branch/{name}")
    space = rows(root / "files.csv") + rows(root / "synthetic.csv")
    for row in space:
        ours, theirs = int(row["strata_disk"]), int(row["layerfs_disk"])
        if row["verified"] != "pass" or not 0 < ours < theirs:
            failures.append(f"disk/{row['pattern']}")
    if not len(space) > 4 or not all(math.isfinite(float(r["ratio"])) for r in rates):
        raise ValueError("missing allocation or throughput evidence")
    print(f"39 VFS operations, {len(WIDE['FILES'])} file counts, 6 branch calls, "
          f"{len(TREE_RATE['CASES'])} tree merges, "
          f"{len(space)} disk samples", flush=True)
    if failures:
        raise SystemExit("Target missed on " + ", ".join(failures))


def main():
    """Require an isolated xmake build, private output directory and explicit external checkout."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("checkout", type=Path)
    parser.add_argument("layerfs", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--file", type=Path, action="append", required=True)
    parser.add_argument("--default-only", action="store_true",
                        help="Skip the optional per-request WAL control. Keep all release gates.")
    parser.add_argument("--workspaces", action="store_true",
                        help="Use a named workspace in a shared volume for every Strata probe")
    args = parser.parse_args()
    os.environ.pop("STRATA_TEST_NATIVE_ONLY", None)
    if args.workspaces:
        os.environ["STRATA_TEST_WORKSPACES"] = "1"
    else:
        os.environ.pop("STRATA_TEST_WORKSPACES", None)
    run = Path(os.environ["NXR_TEST_RUN_DIR"])
    executables = list((run / "build").glob("*/*/release/strata_compression"))
    if len(executables) != 1:
        raise RuntimeError("Build Strata release benchmarks first")
    binaries = executables[0].parent
    root = args.output.resolve()
    root.mkdir()
    (root / "layout.txt").write_text("shared\n" if args.workspaces else "single\n")
    with tempfile.TemporaryDirectory(dir=run) as scratch:
        layer_samples(args.checkout.resolve(strict=True), root, Path(scratch))
        # Reuse the exact SDK executable from the six public branch calls.
        # File setup, CLI exports and cold checks stay outside merge timing.
        tree_failures = TREE_RATE["run"](
            binaries / "strata_daily", args.layerfs.resolve(strict=True),
            Path(scratch) / "layerfs-branch", args.file, root / "merge-trees.csv")
    with tempfile.TemporaryDirectory(dir=run) as scratch:
        strata_samples(binaries, root, Path(scratch), include_wal=not args.default_only)
    for report, inputs in (("files", args.file), ("synthetic", [])):
        command = [sys.executable, "-B", HERE / "compare-space.py", executables[0],
                   args.layerfs.resolve(strict=True), root / (report + ".csv")]
        for path in inputs:
            command.extend(("--file", path.resolve(strict=True)))
        subprocess.run(command, check=True)
    evaluate(root, tree_failures, include_wal=not args.default_only)


if __name__ == "__main__":
    main()
