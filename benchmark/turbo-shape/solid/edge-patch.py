"""Compare picked rims against isolated SMLib and SolidCraft processes, in bounded batches."""

import argparse
from collections import Counter
from contextlib import ExitStack
import hashlib
from itertools import islice
import json
import math
from pathlib import Path
import struct
import subprocess


def decode(row):
    values = list(map(float, row.split()))
    if not values or not all(map(math.isfinite, values)):
        raise ValueError("Missing or nonfinite patch record")
    return values


def integer(value, limit):
    number = int(value)
    if number != value or not 0 < number <= limit:
        raise ValueError(f"Invalid record size {value}")
    return number


def planar(row):
    """Keep native loop starts, signs, knot multiplicities and homogeneous controls."""
    x = decode(row)
    if x[0] != 1 or x[13] != 1:
        raise ValueError("Expected a single face with a single boundary")
    edges = integer(x[14], 10000)
    start = 15 + edges
    if sorted(map(abs, x[15:start])) != list(range(1, edges + 1)):
        raise ValueError("Missing or repeated source edge")
    if x[start] <= 0:
        raise ValueError("Nonpositive area")
    data = dict(plane=x[1:13], incidence=x[13:start], area=x[start:start+1],
                centroid=x[start+1:start+4], knots=[], poles=[])
    i = start + 4
    for _ in range(edges):
        degree, count, length = (integer(v, 20000) for v in x[i:i+3])
        if degree + count + 1 != length:
            raise ValueError("Inconsistent UV degree and knot count")
        data["knots"].extend(x[i:i+3+length])
        i += 3 + length
        data["poles"].extend(x[i:i+3*count])
        i += 3*count
    if i != len(x):
        raise ValueError("Truncated UV trace or trailing fields")
    return data


def boxes(row):
    """Read the three shapes and the six negative or near-tolerance probes."""
    x = decode(row)
    if len(x) != 90 or any(x[i:i+3] != [1, 4, 4] for i in (0, 28, 56)):
        raise ValueError("Unexpected box patch incidence")
    if x[84:] != [0, 0, 0, 1, 0, 0]:
        raise ValueError("Unexpected acceptance or rejection")
    return dict(segments=x[:27]+x[28:55]+x[56:83], area=x[27:84:28], decisions=x[84:])


def bits(values):
    return struct.pack(f">{len(values)}d", *values)


def compare(mode, count, args):
    rust = mode == "solidcraft"
    reference = [args.rust] if rust else [args.smlib, {
        "smlib": "--spline", "tilted": "--spline", "held": "--single", "fixed": "--fixed"
    }[mode]]
    parse = boxes if rust else planar
    expected = count * (2 if mode in ("held", "fixed") else 1)
    key = "--" + mode
    hashes = {name: hashlib.sha256() for name in ("input", "reference", "native")}
    exact, peaks, failures, examples = Counter(), {}, Counter(), {}
    rows = controls = 0
    with ExitStack() as stack:
        binaries = (args.serial, args.parallel)
        streams = [stack.enter_context(subprocess.Popen([path, key, str(count)], stdout=subprocess.PIPE))
                   for path in binaries]
        while lines := list(islice(streams[0].stdout, 512)):
            other = list(islice(streams[1].stdout, len(lines)))
            if lines != other:
                raise RuntimeError(f"{mode} serial and TBB diverged in batch starting at {rows}")
            inputs, native = zip(*(x.rstrip(b"\n").split(b"\t") for x in lines))
            payload = b"\n".join(inputs) + b"\n"
            hashes["input"].update(payload)
            result = subprocess.run(reference, input=payload, stdout=subprocess.PIPE, check=True)
            hashes["reference"].update(result.stdout)
            for request, a, b in zip(inputs, native, result.stdout.splitlines(), strict=True):
                hashes["native"].update(a+b"\n")
                actual, target = parse(a), parse(b)
                controls += len(target.get("poles", [])) // 3
                same = True
                for field in actual:
                    left, right = actual[field], target[field]
                    if len(left) != len(right):
                        raise ValueError(f"{mode} {rows} {field} layout mismatch for {request!r}")
                    diff = max(abs(m-n) for m, n in zip(left, right))
                    peaks[field] = max(peaks.get(field, 0.), diff)
                    if bits(left) == bits(right):
                        exact[field] += 1
                        continue
                    same = False
                    # Never reorient a loop, renumber a trim, or compare a different partition.
                    limit = {"area": 1.e-9, "centroid": 1.e-9, "poles": 1.e-11}.get(field, 0.)
                    if diff > limit or (limit == 0. and not rust):
                        failures[field] += 1
                        examples.setdefault(field, dict(index=rows, fixture=request.decode(),
                                                        reference=right, native=left))
                exact["all"] += int(same)
                rows += 1
        if streams[1].stdout.read(1) or any(p.wait() for p in streams) or rows != expected:
            raise RuntimeError(f"Incomplete {mode} run, got {rows} of {expected}")
    report = dict(rows=rows, controls=controls, exact=dict(exact), peaks=peaks,
                  failures=dict(failures), examples=examples,
                  **{name: value.hexdigest() for name, value in hashes.items()})
    print(mode, rows, dict(exact), peaks, dict(failures), flush=True)
    return report


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("serial", "parallel", "smlib", "rust", "output"):
        parser.add_argument(name, type=Path)
    parser.add_argument("--sweeps", type=int, default=100000)
    parser.add_argument("--tilted", type=int, default=10000)
    parser.add_argument("--boxes", type=int, default=10000)
    parser.add_argument("--rust-boxes", type=int, default=4096)
    args = parser.parse_args()
    groups = dict(smlib=args.sweeps, tilted=args.tilted, held=args.boxes, fixed=args.boxes,
                  solidcraft=args.rust_boxes)
    if min(groups.values()) < 1:
        parser.error("All five groups require at least one fixture")
    results = {key: compare(key, n, args) for key, n in groups.items()}
    report = dict(modes=2, groups=results)
    args.output.write_text(json.dumps(report, indent=2, sort_keys=True) + "\n")
    if any(row["failures"] for row in results.values()):
        raise SystemExit("Inspect recorded differences")


if __name__ == "__main__":
    main()
