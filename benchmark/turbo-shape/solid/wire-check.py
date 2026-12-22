"""Validate the spatial split probe stream against independently linked Rust kernels."""

import argparse
from collections import Counter
import hashlib
import json
from pathlib import Path
import subprocess


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("reference", type=Path)
    parser.add_argument("serial", type=Path)
    parser.add_argument("tbb", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    expected = subprocess.check_output([args.reference])
    lines = expected.splitlines()
    if len(lines) != 100000 + 2048 + 1024:
        raise ValueError("incomplete wire reference stream")
    turns = Counter(int(x) for x in lines[:100000])
    if set(turns) != {-1, 0, 1}:
        raise ValueError("missing loop direction")
    points = 0
    for line in lines[100000:102048]:
        length, count, *coordinates = line.split()
        if int(length) == 0 or int(count) < 1 or len(coordinates) != 3 * int(count):
            raise ValueError("malformed spatial span")
        points += int(count)
    for line in lines[102048:]:
        values = list(map(int, line.split()))
        if len(values) != 8 or values[:3] != [6, 12, 8]:
            raise ValueError("unexpected sheet topology")

    digests = {"reference": hashlib.sha256(expected).hexdigest()}
    for mode in ("serial", "tbb"):
        stream = subprocess.check_output([getattr(args, mode), "--emit"])
        if stream != expected:
            pairs = zip(lines, stream.splitlines())
            first = next((i for i, (a, b) in enumerate(pairs, 1) if a != b), "stream size")
            raise ValueError(f"{mode} mismatch at {first}")
        digests[mode] = hashlib.sha256(stream).hexdigest()
    report = {
        "solidcraft": "2e34587e1c246dbce92b509ae07a7022344798c8",
        "turns": {"positive": turns[1], "negative": turns[-1], "ambiguous": turns[0]},
        "rational_spans": 2048,
        "chord_endpoints": points,
        "bounded_cuts": 512,
        "closed_parts": 1024,
        "sha256": digests,
    }
    args.output.write_text(json.dumps(report, indent=2) + "\n")


if __name__ == "__main__":
    main()
