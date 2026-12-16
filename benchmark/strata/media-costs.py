"""Attribute checked Strata media operations to disjoint stages and rotate control runs."""

import argparse
import csv
from decimal import Decimal
import os
from pathlib import Path
import runpy
import subprocess
import tempfile


STAGES = ("name map get set index commit data pack unpack hash spans page sync verify").split()
COUNTERS = ("read_bytes written_bytes index_read_bytes index_written_bytes slice_hits groups "
            "syncs merge_ns merge_pages").split()
FIELDS = [field for stage in STAGES for field in (stage + "_ns", stage + "_calls")] + COUNTERS
CONTROLS = ("default", "plain", "index1", "release")
EXTRA_CONTROLS = ("whole", "serial", "histogram", "legacy", "spill512")


def parse_costs(text, samples):
    """Reconcile each interval to the ordinary wall clock and reject negative residuals."""
    rows = list(csv.reader(text.splitlines()))
    if len(rows) != 2 * len(samples):
        raise ValueError("Build the measured probe with --strata_io_costs=y and --strata_perf=y")
    for i, sample in enumerate(samples):
        for j, part in enumerate(("front", "barrier")):
            phase, label, elapsed, *values = rows[2 * i + j]
            if phase != sample[0] or label != part or len(values) != len(FIELDS):
                raise ValueError((sample, phase, label, len(values)))
            times = list(map(int, values))
            elapsed = int(elapsed)
            other = elapsed - sum(times[:2 * len(STAGES):2])
            if other < 0 or min(times) < 0:
                raise ValueError("Overlapping stage times")
            if not sample[3 + j]:
                continue
            if abs(Decimal(sample[3 + j]) * 10**9 - elapsed) > 1:
                raise ValueError("Different clock intervals")
            if sample[0].endswith(("read", "first", "repeat", "after")) and not j:
                if times[FIELDS.index("verify_calls")] == 0:
                    raise ValueError("Missing independent read comparisons")
            yield [phase, part, elapsed, other, *times]


def replay(args, compare, corpus, trace, rows, control, scratch):
    """Use a fresh store, require both retained versions and all live bytes to match."""
    env = {k: v for k, v in os.environ.items() if not k.startswith(("STRATA_", "MEDIA_"))}
    env["STRATA_TEST_WORKSPACES"] = "1"
    if args.revisit:
        env["MEDIA_REVISIT"] = "1"
    if control != "release":
        env["MEDIA_COSTS"] = "1"
    if control in ("plain", "index1", *EXTRA_CONTROLS):
        env["MEDIA_CONTROL"] = control
    binary = args.release if control == "release" else args.binary
    with tempfile.TemporaryDirectory(dir=scratch) as temp:
        result = subprocess.run([binary, "strata", corpus / rows[0]["kind"], trace,
                                 Path(temp) / "volume"], cwd=temp, env={**env, "TMPDIR": temp},
                                capture_output=True, text=True, timeout=1200)
        if result.returncode:
            raise RuntimeError(f"{control} failed {result.returncode}\n{result.stderr[-3000:]}")
        size = sum(int(r["bytes"]) for r in rows)
        samples = compare["check"](result.stdout, "strata", len(rows), size,
                                   args.requests, args.revisit)
        if control == "release":
            if result.stderr:
                raise ValueError(result.stderr)
            return samples, []
        costs = list(parse_costs(result.stderr, samples))
        if control == "plain" and any(row[4 + FIELDS.index("pack_calls")] for row in costs):
            raise ValueError("Compression control ignored")
        return samples, costs


def main():
    """Keep the identical trace and the original order of files in every trial."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("corpus", type=Path)
    parser.add_argument("binary", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--release", type=Path, help="Uninstrumented release binary")
    parser.add_argument("--kinds", nargs="+")
    parser.add_argument("--controls", nargs="+", choices=(*CONTROLS, *EXTRA_CONTROLS))
    parser.add_argument("--rounds", type=int, default=3)
    parser.add_argument("--requests", type=int, default=8192)
    parser.add_argument("--revisit", action="store_true")
    args = parser.parse_args()
    args.binary = args.binary.resolve(strict=True)
    if args.release:
        args.release = args.release.resolve(strict=True)
    controls = args.controls or (CONTROLS if args.release else CONTROLS[:-1])
    if "release" in controls and not args.release:
        parser.error("The release control needs --release")
    if min(args.rounds, args.requests) < 1 or len(set(controls)) != len(controls):
        parser.error("Use positive counts and distinct controls")
    corpus = args.corpus.resolve(strict=True)
    compare = runpy.run_path(str(Path(__file__).with_name("compare-media-io.py")))
    with (corpus / "manifest.csv").open() as manifest:
        entries = list(csv.DictReader(manifest))
    kinds = args.kinds or list(dict.fromkeys(r["kind"] for r in entries))
    if len(set(kinds)) != len(kinds) or any(Path(k).name != k or k in ("", "..") for k in kinds):
        parser.error("Use unique class names from the manifest")
    args.output.mkdir()
    header = "trial seed kind control trace_sha256 verified".split()
    with (args.output / "costs.csv").open("x", newline="") as timing, \
            (args.output / "rates.csv").open("x", newline="") as throughput, \
            tempfile.TemporaryDirectory(dir=corpus.parent) as scratch:
        costs = csv.writer(timing, lineterminator="\n")
        rates = csv.writer(throughput, lineterminator="\n")
        costs.writerow(header + ["phase", "part", "elapsed_ns", "other_ns"] + FIELDS)
        rates.writerow(header + ("phase ops bytes seconds barrier_s front with_barrier p50_us "
                                 "p99_us max_us").split())
        for trial in range(1, args.rounds + 1):
            seed = 6320 + trial
            for i, kind in enumerate(kinds):
                rows = [r for r in entries if r["kind"] == kind]
                trace = Path(scratch) / f"{trial}-{kind}"
                sha = compare["schedule"](rows, args.requests, seed, trace)
                first = (trial - 1 + i) % len(controls)
                for control in controls[first:] + controls[:first]:
                    results, events = replay(args, compare, corpus, trace, rows, control, scratch)
                    prefix = [trial, seed, kind, control, sha, "pass"]
                    rates.writerows(prefix + row for row in results)
                    costs.writerows(prefix + row for row in events)
                    throughput.flush()
                    timing.flush()
                    print(trial, kind, control, *(row[5] for row in results), flush=True)


if __name__ == "__main__":
    main()
