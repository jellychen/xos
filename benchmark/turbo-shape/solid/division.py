"""Compare both tagged SMLib slice results with the held division API."""

import argparse
import hashlib
import json
from pathlib import Path
from collections import Counter
from statistics import median
import struct
import subprocess


CASES = {"emit": 1024, "holdout": 2048, "oblique": 2048, "diagonal": 2048, "translated": 2048}


def sample(program, mode):
    """Read four lines per box, with no dependence on local topology numbering."""
    records = subprocess.check_output([program, "--" + mode], text=True).splitlines()
    if len(records) != 4 * CASES[mode]:
        raise ValueError(f"{program} emitted {len(records)} lines")
    return records


def coordinate(bits):
    """Restore a coordinate without decimal rounding or signed zero normalization."""
    return struct.unpack(">d", int(bits).to_bytes(8, "big"))[0]


def compare(reference, candidate):
    """Require matching labels and dyadic corners and measure floating point differences."""
    groups = set()
    changed = 0
    maximum = 0.
    first = None
    for index, (expected, actual) in enumerate(zip(reference, candidate, strict=True)):
        for left, right in zip(expected.split(), actual.split(), strict=True):
            parent, *a = left.split(",")
            origin, *b = right.split(",")
            if parent != origin:
                raise ValueError(f"source mismatch on line {index + 1}")
            for x, y in zip(a, b, strict=True):
                if x == y:
                    continue
                u, v = coordinate(x), coordinate(y)
                if round(u * 4096) != round(v * 4096):
                    raise ValueError(f"corner mismatch on line {index + 1}")
                changed += 1
                groups.add(index // 4)
                maximum = max(maximum, abs(u - v))
                if first is None:
                    first = dict(box=index // 4, reference=u, candidate=v)
    shapes = Counter(row.split()[0].count(",") // 3 for row in reference[::4])
    faces = sum(len(row.split()) for row in reference[::2])
    edges = sum(len(row.split()) for row in reference[1::2])
    return dict(boxes=len(reference) // 4, halves=len(reference) // 2,
                faces=faces, edges=edges, section_sizes=dict(sorted(shapes.items())),
                label_or_grid_mismatches=0, boxes_with_bit_differences=len(groups),
                differing_coordinate_occurrences=changed, maximum_absolute_error=maximum,
                first_difference=first)


def digest(rows):
    """Identify complete ordered records, including signed zeros and repeated vertices."""
    return hashlib.sha256("\n".join(rows).encode()).hexdigest()


def measure(args):
    """Alternate executable order. Each run sums only the two-side slicing calls."""
    programs = {"smlib": args.reference, "serial": args.serial, "tbb": args.parallel}
    samples = {name: [] for name in programs}
    for i in range(args.runs + 1):
        for name in reversed(programs) if i % 2 else programs:
            elapsed = int(subprocess.check_output([programs[name], "--time"], text=True))
            if elapsed <= 0:
                raise ValueError("invalid duration")
            if i:
                samples[name].append(elapsed)
    typical = {key: median(values) for key, values in samples.items()}
    return dict(boxes_per_run=sum(CASES.values()), measured_runs=args.runs, warmups=1,
                nanoseconds=samples, median_ns=typical,
                ratio={k: typical["smlib"] / typical[k] for k in ("serial", "tbb")})


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("reference", type=Path)
    parser.add_argument("serial", type=Path)
    parser.add_argument("parallel", type=Path)
    parser.add_argument("report", type=Path)
    parser.add_argument("--timing", type=Path)
    parser.add_argument("--runs", type=int, default=5)
    args = parser.parse_args()
    if args.runs < 1:
        parser.error("at least one measured run is required")
    suites = {}
    for mode in CASES:
        serial = sample(args.serial, mode)
        if serial != sample(args.parallel, mode):
            raise ValueError(f"serial and parallel builds disagree in {mode}")
        reference = sample(args.reference, mode)
        suite = compare(reference, serial)
        suite["reference_sha256"] = digest(reference)
        suite["native_sha256"] = digest(serial)
        suites[mode] = suite
    result = {key: sum(item[key] for item in suites.values())
              for key in ("boxes", "halves", "faces", "edges", "label_or_grid_mismatches",
                          "boxes_with_bit_differences", "differing_coordinate_occurrences")}
    result["maximum_absolute_error"] = max(item["maximum_absolute_error"] for item in suites.values())
    result["serial_parallel_bit_equal"] = True
    result["suites"] = suites
    text = json.dumps(result, indent=2)
    args.report.write_text(text + "\n", encoding="utf8")
    print(text)
    if result["boxes_with_bit_differences"]:
        raise ValueError("slicing coordinates differ from SMLib")
    if args.timing:
        timing = json.dumps(measure(args), indent=2)
        args.timing.write_text(timing + "\n", encoding="utf8")
        print(timing)


if __name__ == "__main__":
    main()
