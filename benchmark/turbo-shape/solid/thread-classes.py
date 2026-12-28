"""Replay independent thread class, drill interval, callout and cutter queries."""

import argparse
from collections import Counter
import hashlib
import json
import math
from pathlib import Path
import random
import statistics
import struct
import subprocess
import time


def sizes():
    yield from """M8-6H
M8-6g-LH
M8xPh2.5P1.25
M8xPh2P1-5G
MJ8x1-4h6h
M8-6H6H
M8-6h6H
M8-6G
Tr 16x8(P4)-LH
Tr 16x4-7e
1/4-20 UNC-2B-LH
1/4-20 UNJ-3A
G 1/2 A
G 1/2-A
R1/2
1/2-10 ACME-2G
1-3/4-16 BUTT-2B
M9.33x1.234
1 1/8-25.25 UNS
1.1100-12.5 ACME
M8xPh9P1
M8xPh3P2
M8-6X
M 8 × 1,25 – 6h LH
M6-4H
1/4-20 UNC-2A
1/4-20 UNC-2C
Tr 12x6(P3)
BSPP1/2
BSPT 1/4
Rp1/4
Rc1/2
M8-5g6g
M8-5H6H
M8-4H5H
M8-3h4h
M8-6e
M8-6f
M8-6G-LH""".splitlines()
    rng = random.Random(197391)
    for i in range(10000):
        item = [0, 1, 2, 7, 17, 18, 19, 21, 22][i % 9]
        if item in (7, 17, 18, 22):
            d = rng.randrange(1, 121) / 16 if i % 2 else rng.randrange(600, 55000) / 10000
            n = rng.choice([1., 2.5, 3., 6., 8., 11.5, 12., 16., 20., 32., 48.]) if i % 4 else rng.randrange(100, 9200) / 100
            if i % 23 == 0:
                d += .000012
            d, p = d * 25.4, 25.4 / n
        else:
            d = rng.randrange(1000, 354000) / 1000
            p = rng.choice([.2, .35, 1., 1.5, 2., 4., 5., 8., 12., 16., 24.]) if i % 2 else rng.randrange(100, 8900) / 1000
        yield f"{item}\t{d}\t{p}"


def extra_queries(catalogue, reads):
    for row in catalogue:
        if row.startswith("series\t"):
            _, _, name, _ = row.split("\t")
            yield f"{name}\t1\tunknown"
        else:
            name, side, grade, _ = row.split("\t")
            yield f"{name}\t{1-int(side)}\t{grade}"
    for name in ("M1", "M8", "M20x1", "M45x1", "M52x0.75", "M80x5", "M8.5x1", "MJ8x1"):
        for letter in "HGefgh":
            for a in range(3, 10):
                for b in range(4, 9):
                    grade = f"{a}{letter}" if a == b else f"{a}{letter}{b}{letter}"
                    yield f"{name}\t{int(letter.isupper())}\t{grade}"
    for row in reads:
        fields = row.split("\t")
        if len(fields) != 10 or fields[3] == "1" or not fields[9]:
            continue
        for label in fields[9].split("|"):
            side, grade = label.split(":")
            yield f"{fields[0]}\t{side}\t{grade}"


def run(path, mode, rows=()):
    payload = "".join(row + "\n" for row in rows)
    return subprocess.check_output([path, mode], input=payload, text=True).splitlines()


def check_read(ref, native):
    for i, (left, right) in enumerate(zip(ref, native, strict=True)):
        x, y = left.split("\t"), right.split("\t")
        if len(x) == len(y) == 10:
            for j in (7, 8):
                x[j] = struct.pack("<d", float(x[j]))
                y[j] = struct.pack("<d", float(y[j]))
        if x != y:
            raise ValueError(f"read {i}: {left} vs {right}")


def validate(key, values):
    """Check physical invariants independently of the Rust result."""
    if len(values) not in (3, 15, 19) or not all(map(math.isfinite, values)):
        raise ValueError(f"{key} incomplete or nonfinite result")
    internal = key.split("\t")[1] == "1"
    if len(values) > 3:
        for offset in (0, 6):
            last = 0.
            for j in (4, 2, 0):
                pair = [x for x in values[offset+j:offset+j+2] if x != -1.]
                if pair:
                    if not last < pair[0] <= pair[-1]:
                        raise ValueError(f"{key} overlapping zones {values}")
                    last = pair[-1]
            if not last:
                raise ValueError(f"{key} empty limits")
    lo, hi, diameter = values[12:15] if len(values) > 3 else values
    if (lo, hi) != (-1., -1.) and not (internal and 0 < lo <= hi):
        raise ValueError(f"{key} drill range {lo} {hi}")
    if len(values) == 19:
        crest, flat, root, depth = values[-4:]
        if (min(crest, root, depth) <= 0 or flat < 0 or diameter != 2 * crest or
                root == crest or (root > crest) != internal):
            raise ValueError(f"{key} cutter {values}")
    elif diameter != -1.:
        raise ValueError(f"{key} unpublished cutter with a diameter")


def check_queries(expected, result):
    counts = Counter()
    for a, b in zip(expected, result, strict=True):
        key, left = a.rsplit("\t", 1)
        name, right = b.rsplit("\t", 1)
        x = list(map(float, left.split()))
        y = list(map(float, right.split()))
        if (key != name or len(x) != len(y) or
                struct.pack(f"<{len(x)}d", *x) != struct.pack(f"<{len(y)}d", *y)):
            raise ValueError(f"{key}: {left} vs {right}")
        validate(name, y)
        counts["numeric_fields"] += len(x)
        counts["queries"] += 1
        counts["limits"] += int(len(x) > 3)
        counts["cutters"] += int(len(x) == 19)
        counts["drill_intervals"] += int((x[12] if len(x) > 3 else x[0]) != -1.)
    return dict(counts)


def measure(binary, requests, expected):
    samples = []
    for _ in range(3):
        begin = time.perf_counter()
        rows = run(binary, "--grade-queries", requests)
        samples.append(1000 * (time.perf_counter() - begin))
        check_queries(expected, rows)
    return round(statistics.median(samples), 3)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("native", "rust", "out"):
        parser.add_argument("--" + name, type=Path, required=True)
    parser.add_argument("--replay", type=Path, action="append", default=[])
    parser.add_argument("--timings", type=Path)
    parser.add_argument("--fixtures", type=Path, help="Replay previously exported Rust rows")
    args = parser.parse_args()
    calls = list(sizes())
    if args.fixtures:
        catalogue = (args.fixtures / "grades").read_text().splitlines()
        reads = (args.fixtures / "rgref").read_text().splitlines()
        if (args.fixtures / "rginput").read_text().splitlines() != calls:
            raise ValueError("different size queries")
    else:
        catalogue = run(args.rust, "--grades")
        reads = run(args.rust, "--read", calls)
    extra = list(extra_queries(catalogue, reads))
    if args.fixtures:
        cases = (args.fixtures / "rmore").read_text().splitlines()
    else:
        cases = run(args.rust, "--grade-queries", extra)
    classes = [r.split("\t")[2:] for r in catalogue if r.startswith("series\t")]
    original = [r for r in catalogue if not r.startswith("series\t")]
    if (len(classes), len(original), len(reads), len(cases)) != (2234, 15397, 10039, 84910):
        raise ValueError("check the catalogue revision and the input generator")
    if [line.rsplit("\t", 1)[0] for line in cases] != extra:
        raise ValueError("reference reordered or skipped queries")
    standard = [line.rsplit("\t", 1)[0] for line in original]
    report = {"catalogue_names": len(classes), "read_write": len(reads),
              "builds": len(args.replay) + 1}
    for binary in [args.native, *args.replay]:
        check_read(reads, run(binary, "--read", calls))
        answers = run(binary, "--grades", (r[0] for r in classes))
        for (name, offered), answer in zip(classes, answers, strict=True):
            if offered != answer:
                raise ValueError(f"{name} grade order {offered} vs {answer}")
        report["catalogue"] = check_queries(original, run(binary, "--grade-queries", standard))
        report["extended"] = check_queries(cases, run(binary, "--grade-queries", extra))
    digest = hashlib.sha256()
    for batch in (catalogue, calls, reads, cases):
        digest.update(("\n".join(batch) + "\n").encode())
    report["reference_sha256"] = digest.hexdigest()
    print(report, flush=True)
    args.out.write_text(json.dumps(report, indent=2) + "\n")
    if args.timings:
        batch = standard[::19]
        results = original[::19]
        data = {"queries": len(batch), "runs": 3,
                "rust_ms": measure(args.rust, batch, results),
                "native_ms": measure(args.native, batch, results)}
        print(data)
        args.timings.write_text(json.dumps(data, indent=2) + "\n")


if __name__ == "__main__":
    main()
