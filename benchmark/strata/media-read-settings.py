"""Measure the same 4 KiB trace before and after a fresh Strata volume open."""

import argparse
import csv
import os
from pathlib import Path
import runpy
import subprocess
import tempfile


SETTINGS = ("default", "no-compression", "page32", "page16", "no-cache")


def run(args, compare, rows, source, trace, setting, scratch, binary):
    """Run one fresh volume, checking all requests, the full reopened scan and EOF."""
    env = {key: value for key, value in os.environ.items()
           if not key.startswith(("STRATA_", "MEDIA_"))}
    env.update(STRATA_TEST_WORKSPACES="1", MEDIA_READ_PROFILE="1", MEDIA_REVISIT="1")
    with tempfile.TemporaryDirectory(dir=scratch) as work:
        cmd = [binary, "strata", source, trace, Path(work) / "store", setting]
        result = subprocess.run(cmd, cwd=work, env={**env, "TMPDIR": work}, text=True,
                                capture_output=True, timeout=900)
        if result.returncode:
            raise RuntimeError(f"{setting} failed {result.returncode}\n{result.stderr}")
        size = sum(int(r["bytes"]) for r in rows)
        data = compare["check"](result.stdout, "strata", len(rows), size,
                                args.requests, revisit=True, reopen=True)
        events = list(csv.reader(result.stderr.splitlines()))
        if len(events) != len(data) + 1 or events[4][0] != "allocated":
            raise ValueError(events)
        allocated = int(events.pop(4)[1])
        if allocated <= 0 or [r[0] for r in events] != [r[0] for r in data]:
            raise ValueError(events)
        for record, traffic in zip(data, events):
            if len(traffic) != 6:
                raise ValueError(traffic)
            yield [allocated, *record, *map(int, traffic[1:])]


def main():
    """Change only one creation option per run and rotate run order for every seed."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("corpus", type=Path)
    parser.add_argument("binary", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--baseline", type=Path, help="Alternate two builds on every trace")
    parser.add_argument("--rounds", type=int, default=3)
    parser.add_argument("--requests", type=int, default=8192)
    parser.add_argument("--settings", nargs="+", choices=SETTINGS, default=SETTINGS)
    parser.add_argument("--kinds", nargs="+", default=["audio"], choices=["audio", "image", "video"])
    args = parser.parse_args()
    if min(args.rounds, args.requests) <= 0:
        parser.error("Positive round and request counts required")
    args.binary = args.binary.resolve(strict=True)
    builds = [("after", args.binary)]
    if args.baseline:
        builds.append(("before", args.baseline.resolve(strict=True)))
    corpus = args.corpus.resolve(strict=True)
    compare = runpy.run_path(str(Path(__file__).with_name("compare-media-io.py")))
    with (corpus / "manifest.csv").open() as manifest:
        entries = list(csv.DictReader(manifest))
    with args.output.open("x", newline="") as log, tempfile.TemporaryDirectory(dir=corpus.parent) as tmp:
        writer = csv.writer(log, lineterminator="\n")
        header = ("trial seed kind setting allocated_bytes phase ops bytes seconds barrier_s "
                  "front with_barrier p50_us p99_us max_us content_reads content_bytes "
                  "slice_hits groups metadata_bytes trace_sha256 verified").split()
        writer.writerow(header + (["build"] if args.baseline else []))
        for trial in range(1, args.rounds + 1):
            seed = 6320 + trial
            for index, kind in enumerate(args.kinds):
                rows = [r for r in entries if r["kind"] == kind]
                trace = Path(tmp) / f"{trial}-{kind}"
                sha = compare["schedule"](rows, args.requests, seed, trace)
                start = (index + trial - 1) % len(args.settings)
                for setting in args.settings[start:] + args.settings[:start]:
                    order = builds if (index + trial) % 2 else builds[::-1]
                    for label, binary in order:
                        values = list(run(args, compare, rows, corpus / kind, trace, setting, tmp, binary))
                        tag = [label] if args.baseline else []
                        for value in values:
                            writer.writerow([trial, seed, kind, setting, *value, sha, "pass", *tag])
                        log.flush()
                        print(trial, kind, setting, *tag, *(r[6] for r in values), flush=True)


if __name__ == "__main__":
    main()
