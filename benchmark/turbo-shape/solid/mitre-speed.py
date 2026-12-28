"""Check every independent sample bit before timing either batch evaluator."""

import argparse
from array import array
from hashlib import sha256
import json
from pathlib import Path
from statistics import median
from time import process_time_ns

import mitres


def verify(sampler, knots, poles, direction):
    """Compare every coordinate including the signs of zero, before taking any distances."""
    expected = array("d")
    for j in range(65):
        expected.extend(mitres.curve(knots, poles, j / 64.))
    for point in mitres.chord_samples(poles, direction):
        expected.extend(point)
    actual = sampler.samples(knots, poles, direction)
    if actual.tobytes() != expected.tobytes():
        index = next(i for i, (x, y) in enumerate(zip(expected, actual)) if x.hex() != y.hex())
        raise ValueError(("sample mismatch", index, expected[index], actual[index]))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("sampler", "reference", "candidate", "output"):
        parser.add_argument(name, type=Path)
    parser.add_argument("--count", type=int, default=1000)
    args = parser.parse_args()
    sampler = mitres.Sampler(args.sampler)
    data = [p.read_text().splitlines()[:args.count] for p in (args.reference, args.candidate)]
    if args.count < 1 or any(len(lines) != args.count for lines in data):
        raise ValueError("incomplete input")
    batch = []
    for native, local in zip(*data, strict=True):
        if native.split()[0] != local.split()[0]:
            raise ValueError("unmatched input")
        knots, poles = mitres.decode(native, False)[3:5]
        nodes, controls = mitres.decode(local, True)[3:5]
        direction = tuple(b-a for a, b in zip(poles[0][:3], poles[-1][:3]))
        verify(sampler, knots, poles, direction)
        verify(sampler, nodes, controls, direction)
        batch.append((knots, poles, nodes, controls))
    timings = {"python": [], "native": []}
    paths = [("python", mitres.sample_errors), ("native", sampler)]
    expected = None
    for i in range(5):
        for key, run in paths[::1 if i % 2 == 0 else -1]:
            start = process_time_ns()
            results = [run(*row) for row in batch]
            timings[key].append(process_time_ns() - start)
            if expected is None:
                expected = results
            if results != expected:
                raise ValueError("different distances")
    ratio = median(timings["python"]) / median(timings["native"])
    record = dict(rows=len(batch), coordinates_equal=len(batch)*780,
                  hashes=[mitres.digest(lines) for lines in data], cpu_ns=timings, speedup=ratio,
                  distances_sha256=sha256(repr(expected).encode()).hexdigest())
    args.output.write_text(json.dumps(record, sort_keys=True, indent=2)+"\n")
    print(record)


if __name__ == "__main__":
    main()
