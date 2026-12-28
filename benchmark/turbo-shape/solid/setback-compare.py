"""Replay native SMLib setbacks, preserving failed and nonmanifold rows."""

import argparse
import hashlib
import json
import math
from pathlib import Path
import statistics
import subprocess

REFERENCE_SHA256 = "af533e03a09311aef5901c047ad6400933760d65cdf9ecff12cc54c5b66621a6"

# Compare the same 28 positive edits as the previous report separately from the
# additional successes. The main maxima still include every accepted case.
RECOVERED = {
    *((60, 40, 20, corner, 5, 8) for corner in (0, 2)),
    *((60, 40, 20, corner, 5, 11) for corner in (1, 3)),
    *((38, 62, 50, corner, 7, 14) for corner in (1, 3)),
}
PENDING = {
    *((60, 40, 20, corner, 5, 8) for corner in range(4, 8)),
    *((60, 40, 20, corner, 5, 19) for corner in (1, 3)),
}


def cases():
    """Cover every directed vertex of a block, varying radii, travel and proportions."""
    for corner in range(8):
        yield 60, 40, 20, corner, 5, 8
    for x, y, z, r, d in (
        (60, 40, 20, 3, 6),
        (60, 40, 20, 2, 3),
        (60, 40, 20, 5, 7),
        (60, 40, 20, 5, 9),
        (60, 40, 20, 5, 10),
        (60, 40, 20, 5, 11),
        (80, 50, 35, 7, 11),
        (25, 28, 22, 2, 4),
        (24, 36, 27, 4, 7),
        (38, 62, 50, 7, 14),
        (12, 16, 18, 1, 1.5),
        (60, 40, 20, 5, 4),
        (60, 40, 20, 5, 20),
        (60, 40, 20, 5, 19),
    ):
        for corner in (1, 3):
            yield x, y, z, corner, r, d
    yield 60, 40, 20, 7, 5, 11
    yield 60, 40, 40, 0, 3, 6
    yield 60, 40, 40, 2, 3, 6
    yield 60, 40, 20, 7, 5, 4
    for corner in range(8):
        yield 16, 16, 16, corner, 5, 8
    yield 60, 40, 20, 1, 5, 0
    yield 60, 40, 20, 1, 5, 5


def read(binary, rows):
    """Keep the whole ordered output so a failed solve cannot shift later comparisons."""
    raw = subprocess.check_output([binary], input=rows, text=True)
    return raw.splitlines()


def parse(raw, stopped):
    """Read the six ordered 9-by-9 grids and the stored 3D positions."""
    values = list(map(float, raw.split()))
    count, edges, faces, patches = (23, 36, 15, 6) if stopped else (13, 21, 10, 0)
    if len(values) != 8 + 3 * (count + patches * 81) or values[2:6] != [1, count, edges, faces]:
        raise ValueError("missing native geometry or unexpected incidence")
    if not all(map(math.isfinite, values)) or min(values[6:8]) <= 0:
        raise ValueError("nonfinite or negative property")
    points = [values[i:i+3] for i in range(8, len(values), 3)]
    return values[0], values[6:8], points[:count], [points[i:i+81] for i in range(count, len(points), 81)]


def orientations():
    """Allow exactly one rigid reindexing of an entire parameter rectangle."""
    for flip_x in (False, True):
        for flip_y in (False, True):
            grid = [(8-i if flip_x else i, 8-j if flip_y else j) for i in range(9) for j in range(9)]
            yield [9*x+y for x, y in grid]
            yield [9*y+x for x, y in grid]


def distance(a, b, maps):
    """Minimize maximum sample error only over rectangle symmetries."""
    return min(max(math.dist(p, b[i]) for p, i in zip(a, order)) for order in maps)


def match(a, b, measure):
    """Require one-to-one correspondence rather than independent nearest samples."""
    pairs = [min((measure(p, q), i) for i, q in enumerate(b)) for p in a]
    if len({i for _, i in pairs}) != len(b):
        raise ValueError("non-bijective correspondence")
    return max(error for error, _ in pairs)


def digest(lines):
    """Keep statuses and every full-precision sample, excluding wall time."""
    return hashlib.sha256("".join(s.split(" ", 1)[1]+"\n" for s in lines).encode()).hexdigest()


def compare(reference, current):
    """Track separately every unsupported reference result and every geometric mismatch."""
    maps = list(orientations())
    skipped = []
    invalid = []
    failed = []
    errors = []
    accepted_rows = []
    previous_errors = []
    previous_us = []
    patch_count = 0
    native_us = []
    local_us = []
    for row, a, b in zip(cases(), reference, current, strict=True):
        status = a.split()
        accepted = b.split()[1] == "1"
        if status[1] != "1000" or status[2] != "1":
            if accepted:
                raise ValueError(f"unsafe publication for {row}")
            if status[1] == "1000":
                invalid.append([row, list(map(int, status[3:6]))])
            else:
                failed.append([row, int(status[1])])
            continue
        if not accepted:
            if row not in PENDING:
                raise ValueError(f"lost a previously certified edit {row}")
            skipped.append(row)
            continue
        stopped = row[-1] > 0
        ta, pa, va, sa = parse(a, stopped)
        tb, pb, vb, sb = parse(b, stopped)
        if stopped:
            native_us.append(ta)
            local_us.append(tb)
            patch_count += len(sa)
        vertices = match(va, vb, math.dist)
        patches = match(sa, sb, lambda p, q: distance(p, q, maps)) if stopped else 0.0
        v, area = [abs(x-y)/x for x, y in zip(pa, pb)]
        errors.append((vertices, patches, v, area))
        accepted_rows.append(row)
        if stopped and row not in RECOVERED and row not in PENDING:
            previous_errors.append(errors[-1])
            previous_us.append(tb)
        if vertices > 5.e-5 or patches > 1.e-4 or max(v, area) > 1.e-6:
            raise ValueError(f"outside comparison tolerances {row} {errors[-1]}")
    if len(previous_errors) != 28 or len(native_us) < 34 or len(errors) - len(native_us) != 1:
        raise ValueError("setback or zero-travel coverage regression")
    maxima = list(map(max, zip(*errors)))
    labels = ("vertex_mm", "patch_mm", "relative_volume", "relative_area")
    return {
        "reference_commit": "3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5",
        "rows": len(reference),
        "jointly_accepted": len(errors),
        "positive_setbacks": len(native_us),
        "patch_positions": patch_count * 81,
        "max_error": dict(zip(labels, maxima)),
        "worst_input": {
            label: accepted_rows[values.index(maximum)]
            for label, values, maximum in zip(labels, zip(*errors), maxima)
        },
        "previous_positive_subset": {
            "rows": len(previous_errors),
            "max_error": dict(zip(labels, map(max, zip(*previous_errors)))),
            "median_local_edit_microseconds": statistics.median(previous_us),
        },
        "reference_errors": failed,
        "reference_nonmanifold": invalid,
        "unresolved_reference_success": skipped,
        "median_positive_edit_microseconds": {
            "smlib": statistics.median(native_us),
            "local": statistics.median(local_us),
        },
        "reference_sha256": digest(reference),
        "local_sha256": digest(current),
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("reference", type=Path, help="NVIDIA executable or checked .txt capture")
    parser.add_argument("local", type=Path)
    parser.add_argument("--output", type=Path)
    args = parser.parse_args()
    subprocess.run([args.local, "--self-test"], check=True)
    source = "".join(" ".join(map(str, row))+"\n" for row in cases())
    if args.reference.suffix == ".txt":
        reference = args.reference.read_text().splitlines()
        if digest(reference) != REFERENCE_SHA256:
            raise ValueError("unrecognized setback reference capture")
    else:
        reference = read(args.reference, source)
    report = compare(reference, read(args.local, source))
    text = json.dumps(report, indent=2)+"\n"
    if args.output:
        args.output.write_text(text)
    print(text, end="")


if __name__ == "__main__":
    main()
