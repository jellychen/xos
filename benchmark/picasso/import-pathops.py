#!/usr/bin/env python3
"""Read numeric path fixtures from a local m144 PathOpsBattles.cpp for differential testing."""

import argparse
import math
import re
import struct
from pathlib import Path


def scalar(text):
    """Decode a decimal or bit-pattern coordinate at single precision."""
    text = text.strip()
    bits = re.fullmatch(r"SkBits2Float\((0x[\da-fA-F]+)\)", text)
    if bits:
        return struct.unpack(">f", bytes.fromhex(bits[1][2:].zfill(8)))[0]
    return struct.unpack(">f", struct.pack(">f", float(text.removesuffix("f"))))[0]


def operands(body):
    """Extract both builders in draw order, retaining open contours."""
    pair = [[], []]
    index = 0
    verbs = {"moveTo": "M", "lineTo": "L", "quadTo": "Q", "cubicTo": "C", "close": "Z"}
    for builder, method, values in re.findall(r"\b(path[12]?)\.(\w+)\(([^;]*?)\);", body):
        if method == "reset":
            index = 1
        elif method in verbs:
            points = [scalar(v) for v in values.split(",")] if values else []
            verb = verbs[method]
            if len(points) != {"M": 2, "L": 2, "Q": 4, "C": 6, "Z": 0}[verb]:
                raise ValueError(f"Bad {method} arguments")
            pair[1 if builder == "path2" else index].append((verb, points))
        elif method not in ("setFillType", "detach"):
            raise ValueError(f"Unexpected method {method}")
    if not all(pair):
        raise ValueError("Missing operand")
    return pair


def write_pair(pair, output, raw):
    """Optionally fit both control hulls into a common 64-pixel view."""
    values = [v for path in pair for _, points in path for v in points]
    axes = [values[::2], values[1::2]]
    width = max(max(axis) - min(axis) for axis in axes)
    scale = 56 / width if width else 1
    centers = [(max(axis) + min(axis)) / 2 for axis in axes]
    for path in pair:
        words = []
        for verb, points in path:
            words.append(verb)
            for i, v in enumerate(points):
                value = v if raw else 32 + (v - centers[i % 2]) * scale
                if not math.isfinite(value) or abs(value) > 1048576:
                    raise ValueError("Coordinate outside Picasso domain")
                words.append(str(struct.unpack(">f", struct.pack(">f", value))[0]))
        print(*words, file=output)


def main():
    """Number each input pair in file order and print the seed index."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--raw", action="store_true", help="Preserve original coordinates")
    args = parser.parse_args()
    text = re.sub(r"//[^\n]*|/\*.*?\*/", "", args.source.read_text(), flags=re.S)
    cases = re.findall(r"static void (\w+)\([^{}]*?\)\s*\{([^{}]*?)\}", text)
    count = 0
    with args.output.open("w") as output:
        for name, body in cases:
            if "testPathOp(" in body:
                write_pair(operands(body), output, args.raw)
                print(count, name)
                count += 1
    if not count or count != text.count("testPathOp("):
        raise ValueError("Could not parse every testPathOp input")


if __name__ == "__main__":
    main()
