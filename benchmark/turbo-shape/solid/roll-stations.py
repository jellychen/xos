"""Compare SMLib and C++ roll crossings and regular UV predictions on both mitre cohorts."""

import argparse
from collections import Counter
from concurrent.futures import ThreadPoolExecutor
import hashlib
import json
import math
from pathlib import Path
import re
import struct
import subprocess
import tempfile


RESULTS = Path(__file__).parent / "results/release"


def digest(data):
    return hashlib.sha256(data).hexdigest()


def records(trace):
    """Withhold even the initial coordinates until the candidate has solved the crossing."""
    requests, answers = bytearray(), bytearray()
    counts = Counter()
    rails = []
    first = False
    for index, line in enumerate(trace):
        data, observed = line.split(b" | ")
        label, *tokens = data.split()
        request = tuple(map(float, tokens))
        answer = tuple(map(float, observed.split()))
        if not all(map(math.isfinite, request + answer)):
            raise ValueError(("non-finite observation", index))
        if label == b"roll":
            if len(request) != 18 or len(answer) != 1 or answer[0] <= 0:
                raise ValueError(("invalid support", index))
            if len(rails) == 2:
                if first:
                    raise ValueError(("missing station", index))
                rails.clear()
            rails.append((answer[0], request))
            if len(rails) == 2:
                rails.sort(reverse=True)
                first = True
                counts["starts"] += 1
                requests.extend(b"R" + struct.pack("=36d", *rails[0][1], *rails[1][1]))
            continue
        if label != b"regular" or len(rails) != 2 or len(request) != 3 or len(answer) != 19:
            raise ValueError(("invalid station", index))
        large, small, distance = request
        if not (large > small and abs(large - rails[0][0]) < 1.e-7 and
                abs(small - rails[1][0]) < 1.e-7 and 0. < answer[14] <= distance):
            raise ValueError(("unexpected predictor", index))
        requests.extend(b"P")
        if first:
            if answer[5] not in (0., 1.):
                raise ValueError(("missing boundary", index))
            counts["from_high" if answer[5] else "from_low"] += 1
            first = False
        else:
            requests.extend(struct.pack("=4d", answer[0], answer[1], answer[4], answer[5]))
        requests.extend(struct.pack("=d", distance))
        answers.extend(struct.pack("=19d", *answer))
        counts["trials"] += 1
        if answer[14] < distance:
            counts["clipped"] += 1
    if first or len(rails) != 2 or counts["starts"] != 8000 or counts["trials"] != 223029:
        raise ValueError(("incomplete trace", counts))
    return counts, requests, answers


def blocks(data, count):
    """Split before roll pairs only. Consume fixed-size payloads even when they contain tag bytes."""
    if count == 1:
        return [data]
    record = re.compile(rb"R.{288}P.{8}(?:P.{40})*", re.DOTALL)
    offsets = [0]
    offset = 0
    for _ in range(8000):
        pair = record.match(data, offset)
        if not pair:
            raise ValueError("incomplete pair")
        if len(offsets) < count and offset >= len(offsets) * len(data) // count:
            offsets.append(offset)
        offset = pair.end()
    if offset != len(data):
        raise ValueError("truncated station inputs")
    offsets.append(offset)
    view = memoryview(data)
    return [view[a:b] for a, b in zip(offsets, offsets[1:])]


def run(executable, data):
    """Rerun the kernel on every record. Never provide an answer stream to the executable."""
    with tempfile.TemporaryFile() as stream:
        stream.write(data)
        stream.seek(0)
        return subprocess.run([executable], stdin=stream, stdout=subprocess.PIPE,
                              check=True, timeout=300).stdout


def verify(tasks, executable, expected, checksum):
    """Compare blocks in original order, including low bits and the sign of every zero."""
    state = hashlib.sha256()
    offset = 0
    for task in tasks:
        actual = task.result()
        end = offset + len(actual)
        if expected is not None and actual != expected[offset:end]:
            pos = next((i for i, x in enumerate(actual, offset)
                        if i >= len(expected) or x != expected[i]), end)
            raise ValueError(("first mismatch", executable, "trial", pos // 152,
                              "field", pos // 8 % 19))
        state.update(actual)
        offset = end
    if state.hexdigest() != checksum:
        raise ValueError(("changed predictor output", executable))
    return checksum


def observe(args):
    """Only unaltered native solids from both known cohorts constitute the baseline."""
    base = json.loads((RESULTS / "mitre-boundary.json").read_bytes())
    native = args.native.read_bytes()
    rows = native.splitlines(keepends=True)
    if len(rows) != 8000 or native != args.observed.read_bytes():
        raise ValueError("instrumentation changed original body outputs")
    report = {"reference": base["reference"]}
    for name, group in (("original", rows[:4000]), ("additional", rows[4000:])):
        report[name] = digest(b"".join(group))
        if report[name] != base[name]["native"]:
            raise ValueError(("changed native bodies", name))
    with args.trace.open("rb") as trace:
        counts, data, expected = records(trace)
    report.update(counts, inputs_sha256=digest(data), expected_sha256=digest(expected))

    return report, data, expected


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("trace", "observed", "native", "serial", "tbb", "sanitized", "output"):
        parser.add_argument("--" + name, type=Path, required=name in ("serial", "output"))
    parser.add_argument("-j", "--jobs", type=int, default=1)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--save-inputs", type=Path)
    mode.add_argument("--prepared", type=Path)
    args = parser.parse_args()
    files = (args.trace, args.observed, args.native)
    if args.prepared:
        if any(files):
            parser.error("provide only the prepared input file for a repeated run")
        pinned = json.loads((RESULTS / "roll-stations.json").read_bytes())
        report = {k: pinned[k] for k in ("reference", "starts", "trials", "inputs_sha256",
                                         "expected_sha256")}
        report["prepared"] = True
        data = args.prepared.read_bytes()
        if digest(data) != report["inputs_sha256"]:
            raise ValueError("wrong prepared station inputs")
        expected = None
    else:
        if not all(files):
            parser.error("--trace, --observed and --native are required for the initial run")
        report, data, expected = observe(args)
    if args.jobs < 1:
        parser.error("jobs must be positive")
    programs = {k: path for k in ("serial", "tbb", "sanitized") if (path := getattr(args, k))}
    pieces = blocks(data, min(8000, max(1, args.jobs // len(programs))))
    with ThreadPoolExecutor(max_workers=args.jobs) as pool:
        jobs = {k: [pool.submit(run, path, part) for part in pieces]
                for k, path in programs.items()}
        # Keep one ordered digest per executable while other independent chunks finish.
        with ThreadPoolExecutor(max_workers=min(args.jobs, len(programs))) as checks:
            results = {key: checks.submit(verify, jobs[key], path, expected, report["expected_sha256"])
                       for key, path in programs.items()}
            report.update((key, job.result()) for key, job in results.items())
    if args.save_inputs:
        with tempfile.NamedTemporaryFile(dir=args.save_inputs.parent, delete=False) as dest:
            dest.write(data)
        Path(dest.name).replace(args.save_inputs)
    args.output.write_text(json.dumps(report, sort_keys=True, indent=2) + "\n")


if __name__ == "__main__":
    main()
