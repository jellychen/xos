#!/usr/bin/env python3
"""Independently verify boolean membership in pathops-tests --dense --dump logs.

Every stored binary64 coordinate is represented as an integer times a common
power of two. Bézier subdivision uses only integer operations. These checks
certify individual off-boundary probes, not the continuous region.
"""

import argparse
import csv
import subprocess
from pathlib import Path


class Unresolved(Exception):
    """The ray origin may be on the boundary. Never count this as a pass."""


class OnLine(Unresolved):
    """The probe lies exactly on a nonzero line segment."""


def coordinate(value):
    """Convert a round-trippable binary64 coordinate to a common integer grid."""
    numerator, denominator = float(value).as_integer_ratio()
    return numerator << (1075 - denominator.bit_length())


def point(pair):
    """Parse a published control point or probe."""
    x, y = pair.split(",")
    return coordinate(x), coordinate(y)


def parse_path(words):
    """Read the public commands and close even implicit fill contours."""
    rule = int(words[1].split("=")[1])
    if rule not in (0, 1):
        raise ValueError("Unresolved fill rule")
    stream = iter(words[2:])
    start = current = None
    segments = []
    for verb in stream:
        if verb in ("M", "Z"):
            if current is not None and current != start:
                segments.append((current, start))
            if verb == "M":
                start = point(next(stream))
            current = start
        elif verb in ("L", "Q", "C") and current is not None:
            controls = tuple(point(next(stream)) for _ in range({"L": 1, "Q": 2, "C": 3}[verb]))
            segments.append((current, *controls))
            current = controls[-1]
        else:
            raise ValueError(f"Invalid command {verb}")
    if current != start:
        segments.append((current, start))
    return rule, segments


def halves(a, b, c, d=None):
    """Split either polynomial degree, scaling by four or eight to retain integer controls."""
    if d is None:
        mid = a + 2 * b + c
        return (4 * a, 2 * (a + b), mid), (mid, 2 * (b + c), 4 * c)
    mid = a + 3 * (b + c) + d
    return (8 * a, 4 * (a + b), 2 * (a + 2 * b + c), mid), (
        mid, 2 * (b + 2 * c + d), 4 * (c + d), 8 * d
    )


def crossing(x, y, depth=0):
    """Signed crossings of the positive horizontal ray, using a half-open y interval."""
    if min(y) > 0 or max(y) < 0 or max(x) < 0:
        return 0
    direction = int(y[-1] > 0) - int(y[0] > 0)
    if min(x) > 0:
        # Back-and-forth crossings on this side cancel in pairs.
        return direction
    if len(x) == 2:
        determinant = x[0] * y[1] - x[1] * y[0]
        if determinant == 0:
            if x[0] == x[1] and y[0] == y[1]:
                return 0
            raise OnLine
        return direction if direction * determinant > 0 else 0
    if depth >= 96 or (not any(y) and min(x) <= 0 <= max(x)):
        raise Unresolved
    left_x, right_x = halves(*x)
    left_y, right_y = halves(*y)
    return crossing(left_x, left_y, depth + 1) + crossing(right_x, right_y, depth + 1)


def inside(path, probe):
    """Classify a probe using exact integer tests on original Bézier coefficients."""
    rule, segments = path
    u, v = probe
    winding = 0
    for segment in segments:
        y = tuple(p[1] - v for p in segment)
        if min(y) <= 0 <= max(y):
            winding += crossing(tuple(p[0] - u for p in segment), y)
    return bool(winding % 2 if rule else winding)


def classify_output(path, probe):
    """Compare output geometry at ambiguous inputs without inferring a set truth."""
    if path is None:
        return "missing"
    try:
        return "inside" if inside(path, probe) else "outside"
    except OnLine:
        return "line"
    except Unresolved:
        return "unresolved"


def cases(text):
    """Reject incomplete replays instead of losing failed operations."""
    case = None
    for line in text.splitlines():
        if line.startswith("seed="):
            if case is not None:
                yield case
            case = dict(field.split("=") for field in line.split())
            case["success"] = case.pop("actual")
            case["probes"] = []
        elif line.startswith("probe="):
            case["probes"].append(line.split()[0].split("=")[1])
        elif line.startswith(("left ", "right ", "actual ", "expected ")):
            fields = line.split()
            case[fields[0]] = parse_path(fields)
    if case is not None:
        yield case


def check(name, text, writer, grid):
    """Test every disputed probe plus a regular grid on all operations in the log."""
    tested = errors = unknown = failed = reference_errors = neighbors = 0
    classified = disagreements = 0
    observed = set()
    for case in cases(text):
        left, right = case["left"], case["right"]
        operation = case["op"]
        key = case["seed"], left[0], right[0], operation
        if key in observed:
            raise ValueError(f"Duplicate case {key}")
        observed.add(key)
        if case["reference"] != str(int("expected" in case)):
            raise ValueError(f"Missing reference data {key}")
        if case["success"] != str(int("actual" in case)):
            raise ValueError(f"Missing native data {key}")
        if "actual" not in case:
            failed += 1
        pending = [(label, False) for label in [*case["probes"], *grid]]
        for label, neighbor in pending:
            try:
                probe = point(label)
                a, b = inside(left, probe), inside(right, probe)
                truth = {
                    "union": a or b,
                    "intersection": a and b,
                    "difference": a and not b,
                    "reverse_difference": b and not a,
                    "xor": a != b,
                }[operation]
                actual = inside(case["actual"], probe) if "actual" in case else None
                ref = inside(case["expected"], probe) if "expected" in case else None
            except Unresolved as error:
                unknown += 1
                actual = classify_output(case.get("actual"), probe)
                ref = classify_output(case.get("expected"), probe)
                if {actual, ref} <= {"line", "inside", "outside"}:
                    classified += 1
                    disagreements += actual != ref
                reason = "line" if isinstance(error, OnLine) else "unresolved"
                writer.writerow((*key, label, reason, actual, ref))
                # Keep the original boundary unresolved. Test the two sides
                # separately so a nearby displaced edge cannot go unnoticed.
                if not neighbor:
                    x, y = map(float, label.split(","))
                    delta = 1 / 4096
                    for dx, dy in ((delta, 0), (-delta, 0), (0, delta), (0, -delta)):
                        pending.append((f"{x + dx},{y + dy}", True))
                continue
            neighbors += neighbor
            tested += 1
            errors += actual != truth
            reference_errors += ref is not None and ref != truth
            if neighbor or label in case["probes"] or actual != truth or (ref is not None and ref != truth):
                writer.writerow((*key, label, truth, actual, ref))
    if len(observed) != 20:
        raise ValueError(f"Expected 20 operations per seed in {name}")
    print(f"{name} checked={tested} picasso_errors={errors} "
          f"skia_errors={reference_errors} unresolved={unknown} missing_results={failed} "
          f"neighbors={neighbors} boundary_compared={classified} "
          f"boundary_differences={disagreements}", flush=True)
    return not (errors or unknown or failed)


def main():
    """Return failure on a wrong or unresolved Picasso result."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("logs", nargs="*", type=Path)
    parser.add_argument("--binary", type=Path, help="Path to picasso_pathops_tests")
    parser.add_argument("--simple", action="store_true", help="Check the separate-contour solver")
    parser.add_argument("--fixtures", type=Path, help="External operand pairs for --binary")
    parser.add_argument("--first", type=int, default=0)
    parser.add_argument("--count", type=int, default=4096)
    parser.add_argument("--report", required=True, type=Path)
    parser.add_argument("--grid", type=int, choices=[1, 2, 4, 8, 16, 32, 64], default=8)
    args = parser.parse_args()
    if bool(args.binary) == bool(args.logs):
        parser.error("Specify either replay logs or --binary")
    if args.first < 0 or args.count <= 0:
        parser.error("Invalid seed range")
    center = 32 // args.grid
    grid = [f"{x + center + 0.21875},{y + center + 0.34375}"
            for x in range(0, 64, 64 // args.grid) for y in range(0, 64, 64 // args.grid)]
    valid = True
    with args.report.open("w", newline="") as output:
        writer = csv.writer(output)
        writer.writerow(("seed", "left", "right", "op", "point", "truth", "picasso", "skia"))
        for filename in args.logs:
            valid &= check(filename.name, filename.read_text(), writer, grid)
        if args.binary:
            extra = ["--fixtures", str(args.fixtures)] if args.fixtures else []
            if args.simple:
                extra.append("--simple")
            for seed in range(args.first, args.first + args.count):
                result = subprocess.run(
                    [str(args.binary.resolve()), *extra, "--seed", str(seed), "--geometry", "--dump"],
                    capture_output=True, text=True, check=False,
                )
                # A strict command mismatch returns 1 and still produces a complete replay.
                if result.returncode not in (0, 1) or "operations=20 " not in result.stdout:
                    raise RuntimeError(f"Failed to replay seed {seed}: {result.stderr[-500:]}")
                valid &= check(f"seed-{seed}", result.stderr, writer, grid)
    return int(not valid)


if __name__ == "__main__":
    raise SystemExit(main())
