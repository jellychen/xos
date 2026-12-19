"""Rotate independent builds and verify all output digests before reporting timings."""

import argparse
import csv
from pathlib import Path
import re
import statistics
import subprocess


def run(program, args, memory):
    """Measure one fresh process, optionally reading total peak resident bytes on macOS."""
    command = [str(program.resolve()), *map(str, args)]
    if memory:
        command = ["/usr/bin/time", "-l", *command]
    result = subprocess.run(command, check=True, stdout=subprocess.PIPE,
                            stderr=subprocess.PIPE, text=True)
    peak = None
    if memory:
        peak = int(re.search(r"(\d+)\s+maximum resident set size", result.stderr)[1])
    return list(csv.reader(result.stdout.splitlines())), peak


def main():
    """Run original, serial and parallel binaries with identical timed inputs."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("baseline", type=Path)
    parser.add_argument("serial", type=Path)
    parser.add_argument("parallel", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--stack", action="store_true")
    parser.add_argument("--previous", type=Path,
                        help="Include the earlier checked parallel modifier executable")
    parser.add_argument("--commit", action="store_true",
                        help="Measure checked stack publication on the two new builds")
    parser.add_argument("--quads", action="store_true")
    parser.add_argument("--memory", action="store_true")
    parser.add_argument("--rounds", type=int, default=7)
    parser.add_argument("--samples", type=int, default=5)
    args = parser.parse_args()
    if args.previous and args.stack:
        parser.error("--previous compares individual modifiers only")
    if args.commit and not args.stack:
        parser.error("--commit requires --stack")
    if min(args.rounds, args.samples) < 1 or not args.samples % 2:
        parser.error("Use positive counts and an odd number of samples")
    sizes = [320, 320, 0] if args.quads else [256, 208, 1]
    builds = {"before" if args.stack else "original": args.baseline}
    if args.previous:
        builds["previous"] = args.previous
    builds.update(serial=args.serial, parallel=args.parallel)
    modes = list(builds)
    records, reference, totals = [], {}, {}
    operations = None
    for index in range(args.rounds):
        rotation = index % len(modes)
        for name in modes[rotation:] + modes[:rotation]:
            with_commit = args.commit and name != "before"
            options = [*sizes, args.samples, 1] if with_commit else [*sizes, args.samples]
            results, peak = run(builds[name], options, args.memory)
            labels = {row[0] for row in results}
            if len(labels) != len(results) or len(labels) != (4 + int(with_commit) if args.stack else 12):
                raise ValueError(f"Missing or duplicate operation in {name}")
            if with_commit:
                labels.remove("commit")
            if operations is None:
                operations = labels
            elif operations != labels:
                raise ValueError(f"Unexpected operation set in {name}")
            for label, milliseconds, digest in results:
                if digest != reference.setdefault(label, digest):
                    raise ValueError(f"Round {index} mismatched {label} in {name}")
                totals.setdefault(label, {}).setdefault(name, []).append(float(milliseconds))
                records.append([*sizes, index, args.samples, name, label, milliseconds, digest, peak])
        print(f"Verified round {index + 1}", flush=True)
    with args.output.open("w") as stream:
        writer = csv.writer(stream, lineterminator="\n")
        writer.writerow(("width", "height", "triangles", "round", "samples", "build",
                         "operation", "median_ms", "digest", "peak_bytes"))
        writer.writerows(records)
    for label, by_mode in totals.items():
        if label == "commit":
            if reference[label] != reference["fresh"]:
                raise ValueError("Published mesh differs from the preview")
            print(label, "no baseline", statistics.median(by_mode["serial"]),
                  statistics.median(by_mode["parallel"]))
            continue
        times = [statistics.median(by_mode[name]) for name in modes]
        print(label, *times, round(times[0] / times[-1], 2))


if __name__ == "__main__":
    main()
