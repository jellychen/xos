"""Repeat the checked 256 MiB comparison with alternating provider order."""

import argparse
import csv
import math
import os
from pathlib import Path
import runpy
from statistics import median
import subprocess
import tempfile


CLIENT = runpy.run_path(str(Path(__file__).with_name("compare-layerfs.py")))
OPERATIONS = ("seq-W", "seq-R", "rand-R", "rand-W", "rand-after", "scan-after")


def collect(provider, program, scratch, env, output):
    """Retain all native, foreground and flush-inclusive readings in the raw log."""
    local = provider == "strata"
    with tempfile.TemporaryDirectory(dir=scratch) as folder:
        result = subprocess.run([program, "compare" if local else folder], cwd=folder,
                                env={**env, "TMPDIR": folder}, text=True, stdout=subprocess.PIPE,
                                check=True, timeout=600)
    output.write_text(result.stdout)
    rates = {name: [] for name in OPERATIONS}
    for line in result.stdout.splitlines():
        if local:
            stage, mode, trial, name, value = line.split()
            if mode != "strata-sync" or (stage == "front") != name.endswith("-W"):
                continue
            if stage not in ("bulk", "front") or int(trial) != len(rates[name]) + 1:
                raise ValueError(line)
        else:
            name, value = line.split()
        rate = float(value)
        if not math.isfinite(rate) or rate <= 0:
            raise ValueError(line)
        rates[name].append(rate)
    if any(len(values) != 3 for values in rates.values()):
        raise ValueError(rates)
    return {name: median(values) for name, values in rates.items()}


def main():
    """Check each individual group without dropping a slower group from the report."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("checkout", type=Path)
    parser.add_argument("binary", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--groups", type=int, default=4)
    args = parser.parse_args()
    if args.groups < 2 or args.groups % 2:
        parser.error("Use an even number of groups, at least two")
    source = args.checkout.resolve(strict=True)
    local = args.binary.resolve(strict=True)
    args.output.mkdir()
    missed = []
    with tempfile.TemporaryDirectory() as folder:
        scratch = Path(folder).resolve()
        env = {key: value for key, value in os.environ.items() if not key.startswith("STRATA_TEST_")}
        env.update(CARGO_TARGET_DIR=str(scratch / "build"), LAYERFS_CALLER="strata-test",
                   STRATA_TEST_WORKSPACES="1", STRATA_TEST_BACKEND="default",
                   STRATA_LAYER_DEFAULTS="1")
        libs = CLIENT["build"](source, env)
        upstream = CLIENT["compile_probe"]("layerfs-bulk", source, scratch, libs, env)
        programs = {"strata": local, "layerfs": upstream}
        with (args.output / "groups.csv").open("x", newline="") as stream:
            writer = csv.writer(stream, lineterminator="\n")
            writer.writerow(("group", "first", "operation", "strata", "layerfs", "ratio"))
            for group in range(1, args.groups + 1):
                order = list(programs) if group % 2 else list(reversed(programs))
                samples = {}
                for name in order:
                    samples[name] = collect(name, programs[name], scratch, env,
                                            args.output / f"{name}-{group}.txt")
                for operation in OPERATIONS:
                    a, b = (samples[name][operation] for name in programs)
                    writer.writerow((group, order[0], operation, a, b, round(a / b, 6)))
                    if a < 3 * b:
                        missed.append((group, operation))
                stream.flush()
                print(f"Finished group {group}, {order[0]} first", flush=True)
    if missed:
        raise SystemExit(f"Target missed on {missed}")


if __name__ == "__main__":
    main()
