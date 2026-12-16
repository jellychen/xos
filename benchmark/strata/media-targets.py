"""Check every matched Strata and LayerFS foreground trial from compare-media-io.py."""

import argparse
import csv
import math
from pathlib import Path
import re
import runpy
from statistics import median
import sys


def samples(source, rounds, kinds, phases):
    """Reject partial runs, mismatched traces, duplicate providers and unverified rows."""
    pairs = {}
    traces = {}
    with source.open(newline="") as stream:
        for row in csv.DictReader(stream):
            engine = row["engine"]
            if engine in ("native", "before"):
                continue
            kind, phase, trial = row["kind"], row["phase"], int(row["trial"])
            key = (kind, phase, trial)
            if (engine not in ("strata", "layerfs") or kind not in kinds or phase not in phases
                    or not 1 <= trial <= rounds or row["verified"] != "pass"):
                raise ValueError(f"Unexpected or unverified sample {key} {engine}")
            trace = (row["seed"], row["trace_sha256"])
            if (not re.fullmatch("[0-9a-f]{64}", trace[1])
                    or traces.setdefault((kind, trial), trace) != trace):
                raise ValueError(f"Different trace for {key}")
            pair = pairs.setdefault(key, {})
            work = (int(row["ops"]), int(row["bytes"]))
            if engine in pair or work[0] <= 0 or work[1] < 0:
                raise ValueError(f"Duplicate or invalid workload {key} {engine}")
            seconds = float(row["seconds"])
            amount = work[1] / (1 << 20) if phase in ("seq-read", "seq-write", "scan-after") else work[0]
            if not math.isfinite(seconds) or seconds <= 0 or amount <= 0:
                raise ValueError(f"Invalid duration or size for {key}")
            rate = amount / seconds
            if not math.isfinite(rate) or round(rate, 3) != float(row["front"]):
                raise ValueError(f"Wrong foreground rate for {key} {engine}")
            pair[engine] = (work, rate)

    for kind in kinds:
        for phase in phases:
            strata, layer = [], []
            for trial in range(1, rounds + 1):
                key = (kind, phase, trial)
                pair = pairs.get(key, {})
                if len(pair) != 2 or pair["strata"][0] != pair["layerfs"][0]:
                    raise ValueError(f"Missing or mismatched pair {key}")
                strata.append(pair["strata"][1])
                layer.append(pair["layerfs"][1])
            ratios = [a / b for a, b in zip(strata, layer)]
            yield (kind, phase, rounds, median(strata) / median(layer), min(ratios),
                   max(ratios), sum(x >= 3 for x in ratios))


def main():
    """Keep every result visible even when a single slow trial fails the requirement."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("trials", type=Path)
    parser.add_argument("--rounds", required=True, type=int)
    parser.add_argument("--kinds", nargs="+", default=["audio", "image", "video"])
    parser.add_argument("--revisit", action="store_true")
    parser.add_argument("--require-3x", action="store_true", help="Fail if any pair is below 3x")
    args = parser.parse_args()
    if args.rounds < 1 or len(set(args.kinds)) != len(args.kinds):
        parser.error("Use a positive round count and distinct kinds")
    phases = runpy.run_path(str(Path(__file__).with_name("compare-media-io.py")))["PHASES"]
    if args.revisit:
        phases = phases[:2] + ("random-first", "random-repeat") + phases[2:]
    rows = list(samples(args.trials, args.rounds, args.kinds, phases))
    writer = csv.writer(sys.stdout, lineterminator="\n")
    writer.writerow("kind phase trials median_ratio min_ratio max_ratio passing_3x".split())
    for kind, phase, count, mid, low, high, passed in rows:
        writer.writerow([kind, phase, count, f"{mid:.6f}", f"{low:.6f}", f"{high:.6f}", passed])
    if args.require_3x and any(row[-1] != args.rounds for row in rows):
        sys.exit(1)


if __name__ == "__main__":
    main()
