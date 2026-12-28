"""Differential verification of the entire rational rotation net in original axis order."""

import argparse
from collections import Counter
import hashlib
from itertools import islice
import json
import math
from pathlib import Path
import random
from statistics import median
import struct
import subprocess


def number(x):
    return struct.unpack("<Q", struct.pack("<d", x))[0]


def decode(x):
    return struct.unpack("<d", struct.pack("<Q", int(x)))[0]


def rows(count):
    rng = random.Random(0x70544e)
    angles = (90., 91., 180., 181., 270., 271., 359.99, 359.999,
              360., .00008, .5, 60., 359.9999997, 90.999999, 180.99999)
    for i in range(count):
        degree = 1 + i % 9
        size = degree + 1 + ((i // 9) % (degree + 1) if i % 3 != 0 else 0)
        group = (i // 7) % 5
        kind = ("cartesian", "tilted", "weighted", "threshold", "poles")[group]
        if group < 2:
            size = degree + 1
        angle = angles[(i // 35 + i % 7) % len(angles)] if group == 3 else rng.uniform(.5, 360.)
        origin = [rng.randint(-250, 250) / 4 for _ in range(3)]
        axis = [rng.uniform(-5., 5.) for _ in range(3)] if group in (1, 2) else [0., 0., 1.]
        data = [i % 2, angle, *origin, *axis]
        for j in range(size):
            p = [origin[k] + rng.uniform(-23., 31.) for k in range(3)]
            if group == 4 and (j == 0 or i % 17 == 1):
                p[:2] = origin[:2]
            w = rng.uniform(.125, 2.) if group == 2 else 1.
            data.extend([*p, w])
        yield kind, (f"{degree} {size} " + " ".join(map(str, map(number, data))) + "\n").encode()


def check_net(line):
    fields = line.split()
    if fields == [b"0"]:
        return 0
    if fields[0] != b"1":
        raise ValueError("Invalid support status")
    i, size = 1, 1
    for _ in range(2):
        degree, count = map(int, fields[i:i+2])
        if not 1 <= degree < count <= 33:
            raise ValueError("Invalid support dimensions")
        size *= count
        end = i + 3 + degree + count
        knots = [decode(v) for v in fields[i+2:end]]
        if (not all(map(math.isfinite, knots)) or knots != sorted(knots) or
                knots[degree] >= knots[count]):
            raise ValueError("Invalid knot vector")
        i = end
    if len(fields) != i + 4 * size or not all(math.isfinite(decode(v)) for v in fields[i:]):
        raise ValueError("Missing or nonfinite controls")
    return size


def run(args, source=None, flags=()):
    if source is None:
        source = rows(args.count)
    counts, errors, samples = {}, [], {}
    hashes = {k: hashlib.sha256() for k in ("input", "serial", "parallel", "smlib")}
    names = ["serial", "smlib", "parallel"]
    start = 0
    while block := list(islice(source, 512)):
        payload = b"".join(row for _, row in block)
        hashes["input"].update(payload)
        results = {}
        for name in names:
            raw = subprocess.check_output([getattr(args, name), *flags], input=payload, timeout=120)
            hashes[name].update(raw)
            results[name] = raw.splitlines()
        if results["parallel"] != results["serial"]:
            raise ValueError(f"Parallel discrepancy at {start}")
        for j, ((kind, row), target, actual) in enumerate(
                zip(block, results["smlib"], results["serial"], strict=True)):
            group = counts.setdefault(kind, Counter())
            group["rows"] += 1
            poles = check_net(target)
            group["poles"] += poles
            group["accepted" if poles else "rejected"] += 1
            group["exact"] += int(actual == target)
            if target != actual and len(errors) < 5:
                errors.append(dict(case=start+j, input=row.decode(), reference=target.decode(),
                                   native=actual.decode()))
        if args.timing:
            for name in names:
                timed = subprocess.check_output([getattr(args, name), *flags, "--time"], input=payload,
                                                timeout=120)
                for record, line in zip(results[name], timed.splitlines(), strict=True):
                    ok, duration = line.split()
                    if record.split()[0] != ok:
                        raise ValueError("Timing branch changed the return status")
                    if ok == b"1":
                        samples.setdefault(name, []).append(int(duration))
        names = names[1:] + names[:1]
        start += len(block)
    report = dict(rows=start, groups=counts, examples=errors,
                  sha256={k: h.hexdigest() for k, h in hashes.items()})
    if args.timing:
        stats = {}
        for name, ns in samples.items():
            ns.sort()
            stats[name] = dict(accepted=len(ns), median_ns=median(ns),
                               p95_ns=ns[math.ceil(len(ns)*.95)-1])
        args.timing.write_text(json.dumps(stats, sort_keys=True, indent=2) + "\n")
    args.output.write_text(json.dumps(report, indent=2, sort_keys=True)+"\n")
    print(start, sum(g["exact"] for g in counts.values()), "rows and exact matches")
    if start != args.count or errors:
        raise SystemExit("Inspect sweep differences")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("serial", "parallel", "smlib", "output"):
        parser.add_argument(key, type=Path)
    parser.add_argument("--count", type=int, default=100000)
    parser.add_argument("--timing", type=Path)
    options = parser.parse_args()
    if options.count < 540:
        parser.error("include all five projection groups and the angular cuts")
    run(options)
