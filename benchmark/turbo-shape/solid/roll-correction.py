"""Replay the two cylindrical intersection corrections using only raw rails and entry data."""

import argparse
from collections import Counter
from concurrent.futures import ThreadPoolExecutor
import csv
import hashlib
import json
import math
from pathlib import Path
import struct
import subprocess


def digest(data):
    return hashlib.sha256(data).hexdigest()


def numbers(row, count):
    data = tuple(map(float, row))
    if len(data) != count or not all(map(math.isfinite, data)):
        raise ValueError(("invalid numeric capture", row))
    return data


def split_trace(trace, ids, rejected):
    """Never send the measured gap, the acceptance decision or final UVs to the solver."""
    inputs = bytearray()
    answers = bytearray()
    stats = Counter()
    cases = []
    observed = set()
    for index, row in enumerate(trace.splitlines()):
        request, output = row.split(b" |")
        kind, *data = request.split()
        if kind == b"roll":
            if output or stats["rolls"] >= 2 * len(ids):
                raise ValueError(("unexpected rail", index))
            inputs.extend(b"R" + struct.pack("=18d", *numbers(data, 18)))
            stats["rolls"] += 1
            continue
        if kind != b"gap" or stats["rolls"] == 0 or stats["rolls"] % 2:
            raise ValueError(("unexpected boundary candidate", index))
        case = ids[stats["rolls"] // 2 - 1]
        seed = numbers(data, 8)
        result = numbers(output.split(), 10)
        before, plane, middle, common, *_, final, accepted = result
        if (any(flag not in (0., 1.) for flag in (plane, common, accepted)) or
                not 0. <= final <= middle <= before or accepted != (final < seed[-1])):
            raise ValueError(("invalid native result", index, case))
        inputs.extend(b"G" + struct.pack("=8d", *seed))
        answers.extend(struct.pack("=10d", *result))
        stats["candidates"] += 1
        stats["initial_outside"] += int(before >= seed[-1])
        stats["plane_solved"] += int(plane)
        stats["normal_solved"] += int(common)
        stats["plane_improved"] += int(middle < before)
        stats["normal_improved"] += int(final < middle)
        stats["accepted"] += int(accepted)
        stats["rejected"] += int(not accepted)
        cases.append(case)
        if not accepted:
            observed.add(case)
    if stats["rolls"] != 2 * len(ids) or not cases or rejected - observed:
        raise ValueError(("incomplete capture", stats, sorted(rejected - observed)))
    return inputs, answers, cases, dict(stats, rejection_bodies=len(observed),
                                         known_gap_rejections=len(rejected))


def replay(program, inputs, expected, cases):
    """Check three flags and seven binary doubles for each candidate, including signed zeros."""
    values = subprocess.run([program], input=inputs, stdout=subprocess.PIPE,
                            timeout=120, check=True).stdout
    if len(values) != len(expected):
        raise ValueError(("output length", program, len(values), len(expected)))
    if values != expected:
        i = next(i for i, (x, y) in enumerate(zip(values, expected)) if x != y)
        raise ValueError(("different response", program, cases[i // 80], i // 80, i % 80 // 8))
    return digest(values)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("serial", "trace", "reference-bodies", "observed-bodies", "output"):
        parser.add_argument("--" + name, type=Path, required=True)
    parser.add_argument("--tbb", type=Path)
    parser.add_argument("--sanitized", type=Path)
    args = parser.parse_args()
    results = Path(__file__).parent / "results/release"
    record = json.loads((results / "surface-pairs.json").read_bytes())
    original = args.reference_bodies.read_bytes()
    if (digest(original) != record["bodies"]["reference"] or
            original != args.observed_bodies.read_bytes()):
        raise ValueError("the native observer changed a full body")
    ids = [int(line.split(None, 1)[0]) for line in original.splitlines()]
    with (results / "mitre-branches.csv").open(newline="") as stream:
        rejected = {int(item["case_id"]) for item in csv.DictReader(stream)
                    if item["branch"] == "native_gap_reject"}
    trace = args.trace.read_bytes()
    inputs, expected, cases, stats = split_trace(trace, ids, rejected)
    report = dict(reference=record["reference"], bodies=len(ids), native_sha256=digest(original),
                  input_sha256=digest(inputs), output_sha256=digest(expected),
                  trace_sha256=digest(trace), **stats)
    programs = {key: getattr(args, key) for key in ("serial", "tbb", "sanitized")
                if getattr(args, key)}
    with ThreadPoolExecutor(max_workers=len(programs)) as pool:
        tasks = {key: pool.submit(replay, path, inputs, expected, cases)
                 for key, path in programs.items()}
        report.update({key: task.result() for key, task in tasks.items()})
    args.output.write_text(json.dumps(report, sort_keys=True, indent=2) + "\n")


if __name__ == "__main__":
    main()
