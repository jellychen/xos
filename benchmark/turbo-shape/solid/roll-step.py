"""Verify the initial four-coordinate Newton solve before correction or contact snapping."""

import argparse
from collections import Counter
from concurrent.futures import ThreadPoolExecutor
import hashlib
import json
import math
from pathlib import Path
import struct
import subprocess
import tempfile


def digest(data):
    return hashlib.sha256(data).hexdigest()


def stream(path):
    """Send only the original six points per roll and the incoming plane predictors."""
    inputs, answers = bytearray(), bytearray()
    counts = Counter()
    radii = []
    has_step = False
    with path.open("rb") as source:
        for index, row in enumerate(source):
            request, output = row.split(b" | ")
            kind, *tokens = request.split()
            data = tuple(map(float, tokens))
            observed = tuple(map(float, output.split()))
            if not all(map(math.isfinite, data + observed)):
                raise ValueError(("nonfinite data", index))
            if kind == b"roll":
                if len(data) != 18 or len(observed) != 1 or observed[0] <= 0:
                    raise ValueError(("invalid roll", index))
                if len(radii) == 2:
                    if not has_step:
                        raise ValueError(("missing Newton steps", index))
                    radii.clear()
                    has_step = False
                radii.append(observed[0])
                counts["rolls"] += 1
                inputs.extend(b"R" + struct.pack("=18d", *data))
                continue
            if kind != b"newton" or len(radii) != 2 or len(data) != 10:
                raise ValueError(("invalid Newton call", index))
            anchor, tolerance, radius, *parameters = data
            if anchor not in (0, 1, 2) or tolerance <= 0.:
                raise ValueError(("invalid plane", index))
            # Only the order bit is passed. Both surface placements are rebuilt locally.
            order, = [j for j, r in enumerate(radii) if abs(radius - r) < 1.e-7]
            inputs.extend(str(order).encode() + struct.pack("=9d", anchor, tolerance, *parameters))
            origin, axis, found, uv = observed[:3], observed[3:6], observed[6], observed[7:]
            if (len(origin) != 3 or abs(math.hypot(*axis) - 1.) > 1.e-12 or
                    found not in (0, 1) or len(uv) != int(found) * 4):
                raise ValueError(("invalid reference outcome", index))
            answers.extend(b"1" + struct.pack("=4d", *uv) if found else b"0")
            label = ("midpoint", "first", "second")[int(anchor)]
            counts[label + ("_found" if found else "_empty")] += 1
            counts["calls"] += 1
            counts["reversed"] += order
            has_step = True
    if not has_step or counts["rolls"] != 8000 or len(radii) != 2:
        raise ValueError("incomplete source")
    return inputs, answers, counts



def blocks(data, count):
    """Split at complete roll pairs. A clipped step never moves to another surface."""
    if count == 1:
        return [data]
    offsets = [0]
    i = 0
    while i < len(data):
        if data[i] == ord("R"):
            if i >= len(offsets) * len(data) // count and len(offsets) < count:
                offsets.append(i)
            if data[i + 145] != ord("R"):
                raise ValueError("unpaired rolls")
            i += 290
        else:
            i += 73
    if i != len(data):
        raise ValueError("truncated predictor")
    offsets.append(i)
    return [memoryview(data)[a:b] for a, b in zip(offsets, offsets[1:])]


def execute(binary, data):
    # A process per block reading a regular file avoids thousands of small pipe
    # writes under Python's interpreter lock on macOS.
    with tempfile.TemporaryFile() as source:
        source.write(data)
        source.seek(0)
        return subprocess.run([binary], stdin=source, stdout=subprocess.PIPE,
                              check=True, timeout=240).stdout


def replay(tasks, expected, checksum, binary):
    """Always rerun the candidate. Prepared replays use the pinned digest of the full answer."""
    actual = b"".join(task.result() for task in tasks)
    if expected is not None and actual != expected:
        position = next((i for i, (x, y) in enumerate(zip(actual, expected)) if x != y),
                        min(len(expected), len(actual)))
        raise ValueError(("first mismatched byte", binary, position))
    if digest(actual) != checksum:
        raise ValueError(("unexpected Newton output", binary))
    return checksum


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("serial", "tbb", "output"):
        parser.add_argument("--" + name, type=Path, required=True)
    for name in ("trace", "observed-bodies", "reference-bodies", "sanitized"):
        parser.add_argument("--" + name, type=Path)
    parser.add_argument("-j", "--jobs", type=int, default=1,
                        help="maximum simultaneous replay processes, one by default")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--save-inputs", type=Path, help="store predictors only after exact comparison")
    mode.add_argument("--prepared", type=Path, help="rerun all candidates on pinned binary inputs")
    args = parser.parse_args()
    results = Path(__file__).parent / "results/release"
    files = (args.trace, args.observed_bodies, args.reference_bodies)
    if args.prepared:
        if any(files):
            parser.error("use --prepared alone for a local replay")
        pinned = json.loads((results / "roll-step.json").read_bytes())
        inputs = args.prepared.read_bytes()
        if digest(inputs) != pinned["inputs_sha256"]:
            raise ValueError("prepared predictors differ from pinned inputs")
        report = {k: pinned[k] for k in ("reference", "calls", "rolls", "inputs_sha256",
                                         "expected_sha256")}
        report["prepared"] = True
        expected = None
    else:
        if not all(files):
            parser.error("provide --trace, --observed-bodies and --reference-bodies")
        prior = json.loads((results / "surface-pairs.json").read_bytes())
        original = args.reference_bodies.read_bytes()
        if (digest(original) != prior["bodies"]["reference"] or
                args.observed_bodies.read_bytes() != original):
            raise ValueError("observer changed original fillet output")
        inputs, expected, stats = stream(args.trace)
        report = dict(reference=prior["reference"], bodies_sha256=digest(original),
                      inputs_sha256=digest(inputs), expected_sha256=digest(expected), **stats)
    if args.jobs < 1:
        parser.error("jobs must be positive")
    programs = {k: path for k in ("serial", "tbb", "sanitized") if (path := getattr(args, k))}
    pieces = blocks(inputs, min(4000, max(1, args.jobs // len(programs))))
    with ThreadPoolExecutor(max_workers=args.jobs) as pool:
        tasks = {k: [pool.submit(execute, path, part) for part in pieces]
                 for k, path in programs.items()}
        for key, path in programs.items():
            report[key] = replay(tasks[key], expected, report["expected_sha256"], path)
    if args.save_inputs:
        with tempfile.NamedTemporaryFile(dir=args.save_inputs.parent, delete=False) as dest:
            dest.write(inputs)
        Path(dest.name).replace(args.save_inputs)
    args.output.write_text(json.dumps(report, indent=2, sort_keys=True) + "\n")


if __name__ == "__main__":
    main()
