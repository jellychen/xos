"""Verify native kernel output against the retained original-implementation fixtures."""

import argparse
import csv
import gzip
import hashlib
import io
import json
import math
import subprocess
import tempfile
from collections import Counter
from pathlib import Path

ROOT = Path(__file__).resolve().parent


def check_boolean(program):
    """Validate volume agreement and enforce simple faces and closed vertex fans."""
    output = subprocess.run([program], check=True, stdout=subprocess.PIPE, text=True)
    actual = csv.DictReader(io.StringIO(output.stdout))
    maximum = 0.0
    fewer = 0
    cases = 0
    with (ROOT / "boolean-reference.csv").open() as rows:
        for old, new in zip(csv.DictReader(rows), actual, strict=True):
            key = old["id"], old["op"]
            if key != (new["id"], new["op"]) or new["computed"] != "1":
                raise ValueError(f"Missing output for {key}")
            if any(int(new[name]) for name in ("invalid_edges", "broken_fans", "repeated")):
                raise ValueError(f"Invalid topology for {key}")
            delta = abs(float(old["volume"]) - float(new["volume"]))
            if not math.isfinite(delta) or delta > 1e-5:
                raise ValueError(f"Volume disagrees for {key} by {delta}")
            maximum = max(maximum, delta)
            fewer += int(new["faces"]) < int(old["faces"])
            cases += 1
    print(f"{cases} boolean results verified, maximum volume error {maximum:.9g}, "
          f"{fewer} with fewer faces")


def compare_stress(rows):
    """Check every source fingerprint and volume, including empty intersections."""
    names = ("union", "intersection", "minus", "reverse", "xor")
    peaks = dict.fromkeys(names, 0.0)
    signatures = set()
    empty = 0
    largest_error = 0.0
    largest_analytic = 0.0
    faces = 0
    with gzip.open(ROOT / "boolean-volumes.csv.gz", "rt") as fixture:
        for index, (old, new) in enumerate(zip(csv.DictReader(fixture), rows, strict=True)):
            if str(index) != new["id"] or any(old[key] != new[key] for key in ("id", "first", "second")):
                raise ValueError(f"Input mismatch in pair {index}")
            signatures.update((new["first"], new["second"]))
            if int(new["defects"]) or int(new["failed"]):
                raise ValueError(f"Boundary failure in pair {index} with flags {new['defects']}")
            for name in names:
                expected, actual = float(old[name]), float(new[name])
                error = abs(expected - actual)
                if not math.isfinite(error) or error > 1e-6 or (expected == 0) != (actual == 0):
                    raise ValueError(f"Pair {index} {name} volumes {expected} and {actual}")
                peaks[name] = max(peaks[name], error)
            empty += int(new["empty"])
            faces += int(new["faces"])
            largest_error = max(largest_error, float(new["error"]))
            largest_analytic = max(largest_analytic, float(new["analytic"]))
    if len(signatures) != 100000:
        raise ValueError(f"Expected 100000 distinct meshes, received {len(signatures)}")
    print(f"Verified {len(signatures)} meshes, 250000 results, {empty} empty, {faces} faces")
    for name, error in peaks.items():
        print(f"{name} maximum absolute volume difference {error:.9g}")
    print(f"Volume identity residual {largest_error:.9g}, analytic residual {largest_analytic:.9g}")


def check_stress(program):
    """Run the full stress suite and check its diagnostics before temporary file cleanup."""
    with tempfile.TemporaryFile(mode="w+") as report:
        status = subprocess.run([program], stdout=report, check=False)
        report.seek(0)
        compare_stress(csv.DictReader(report))
        status.check_returncode()


def check_uv(program, suite):
    """Hash interleaved float32 UV coordinates in original face and corner order."""
    data = json.loads((ROOT / "uv-reference.json").read_text())[suite]
    with tempfile.TemporaryDirectory() as folder:
        binary = Path(folder) / "coordinates.bin"
        args = [program, binary, "1", "0", str(data["cases"]), str(data["resolution"])]
        subprocess.run(args, stdout=subprocess.DEVNULL, check=True)
        with binary.open("rb") as stream:
            digest = hashlib.file_digest(stream, "sha256").hexdigest()
            if digest != data["sha256"]:
                stream.seek(0)
                for case in data.get("models", []):
                    coords = stream.read(case["triangles"] * 24)
                    if hashlib.sha256(coords).hexdigest() != case["sha256"]:
                        raise ValueError(f"First mismatch in {case['family']} case {case['id']}")
                raise ValueError(f"{suite} UV coordinate hash differs")
    print(f"{suite} verified {data['cases']} models, {data['triangles'] * 3} identical corners")


def check_geometry(program, suite):
    """Match each original topology and coordinate stream, preserving element order."""
    reference = json.loads((ROOT / "geometry-reference.json").read_text())[suite]
    rows = 3 if suite == "subdivision" else 1
    lines = subprocess.check_output([program]).splitlines(keepends=True)
    if len(lines) != len(reference) * rows:
        raise ValueError(f"Unexpected {suite} output length")
    for i, expected in enumerate(reference):
        content = b"".join(lines[i * rows:(i + 1) * rows])
        if hashlib.sha256(content).hexdigest() != expected:
            raise ValueError(f"{suite} case {i} disagrees with original output")
    print(f"{suite} verified {len(reference)} cases")


def compare_histories(reference, output):
    """Check target and all three version digests before classifying an original edit."""
    fields = ("seed", "operation", "target", "parent", "edited", "sibling")
    actual = csv.DictReader(io.StringIO(output), fieldnames=fields)
    statistics = Counter()
    for old, new in zip(reference, actual, strict=True):
        key = old["seed"], old["operation"]
        for field in fields:
            if old[field] != new[field]:
                raise ValueError(f"Surface {key} {field} expected {old[field]}, got {new[field]}")
        status = old["original_status"]
        if (old["initial_edit"] == new["edited"]) != (status == "same"):
            raise ValueError(f"Unexpected original comparison for {key}")
        if (old["initial_target"] == new["target"]) != (status in ("same", "pinch")):
            raise ValueError(f"Unexpected surface target for {key}")
        statistics[status] += 1
    return statistics


def check_surface(program):
    """Verify the complete history stream, including repaired and replayed original edits."""
    output = subprocess.check_output([program, "1000"], text=True)
    with gzip.open(ROOT / "surface-reference.csv.gz", "rt") as fixture:
        statistics = compare_histories(csv.DictReader(fixture), output)
    if statistics != Counter(same=19329, pinch=84, degenerate=68, reselected=145):
        raise ValueError(f"Unexpected surface history count {statistics}")
    print(f"Verified {sum(statistics.values())} surface histories, {statistics['same']} unchanged, "
          f"{statistics['pinch']} boundary repairs, {statistics['degenerate']} degenerate and "
          f"{statistics['reselected']} other candidates replayed on an admissible edge")


def check_operators(folder, report):
    """Run each migrated edit separately, including all legacy targets in the fixture."""
    records = []
    histories = {}
    with gzip.open(ROOT / "surface-reference.csv.gz", "rt") as fixture:
        for record in csv.DictReader(fixture):
            histories.setdefault(record["operation"], []).append(record)
    total = Counter()
    program = folder / "ts-surface-history-test"
    for name, reference in histories.items():
        print(f"Checking history {name}", flush=True)
        output = subprocess.check_output([program, "1000", "0", name], text=True)
        counts = compare_histories(reference, output)
        total.update(counts)
        records.append(["history", name, len(reference), counts["same"], counts["pinch"],
                        counts["degenerate"], counts["reselected"]])
    if len(histories) != 23 or total != Counter(same=19329, pinch=84, degenerate=68, reselected=145):
        raise ValueError(f"Incomplete history set {total}")
    for suite, binary, minimum in (("transaction", "surface-operators", 38),
                                   ("catalog", "operator-catalog", 34)):
        program = folder / f"ts-{binary}-test"
        cases = subprocess.check_output([program, "--list"], text=True).splitlines()
        if len(cases) < minimum or len(set(cases)) != len(cases):
            raise ValueError(f"Missing or repeated test names in {suite}")
        for name in cases:
            print(f"Checking {suite} {name}", flush=True)
            run = subprocess.run([program, name], text=True, capture_output=True)
            if run.returncode or "Verified 1 " not in run.stderr:
                raise ValueError(f"{suite} {name} failed with {run.stderr}")
            if name == "dump" and not all(f" {key}[] =" in run.stdout for key in ("vb", "fb", "fv")):
                raise ValueError("Incomplete C++ geometry dump")
            records.append([suite, name, 1, "", "", "", ""])
    subprocess.run([folder / "ts-operator-geometry-test", "100000"], check=True)
    records.append(["analytic", "box-section-mirror-extrude", 100000, "", "", "", ""])
    check_bevel(folder / "ts-surface-bevel-test")
    records.append(["bevel", "all-selections", 17075, 17075, "", "", ""])
    if report:
        with report.open("w", newline="") as stream:
            writer = csv.writer(stream, lineterminator="\n")
            writer.writerow(["suite", "case", "tested", "original_match", "private_pinch",
                             "degenerate_target", "reselected_target"])
            writer.writerows(records)
    print(f"Verified {len(records)} operator test groups including {sum(total.values())} histories")


def check_refinement(program):
    """Compare ordered face data and all thirteen position buffers from the source build."""
    cases = json.loads((ROOT / "subdivision-reference.json").read_text())
    total = 0
    with tempfile.TemporaryDirectory() as folder:
        binary = Path(folder) / "refinement.bin"
        for expected in cases:
            subprocess.run([program, str(expected["case"]), "1", binary], check=True,
                           stdout=subprocess.DEVNULL)
            with binary.open("rb") as stream:
                digest = hashlib.file_digest(stream, "sha256").hexdigest()
            if binary.stat().st_size != expected["bytes"] or digest != expected["sha256"]:
                raise ValueError(f"Refinement buffers differ for {expected['model']}")
            total += expected["bytes"]
    print(f"Verified {len(cases)} refinement cases, {total} bytes in source order")


def check_lathe(program):
    """Require matching coordinate bits and vertex, face and corner order."""
    actual = subprocess.check_output([program, "reference"], text=True)
    with gzip.open(ROOT / "lathe-reference.csv.gz", "rt") as fixture:
        count = 0
        for old, new in zip(fixture, io.StringIO(actual), strict=True):
            if old != new:
                raise ValueError(f"Lathe mismatch at profile {count} with {old} and {new}")
            count += 1
    if count != 1000:
        raise ValueError(f"Incomplete profile corpus with {count} results")
    print(f"Verified {count} indexed revolutions and closed vertex fans")


def check_large(program):
    """Compare all three state digests of each large model with the source kernel."""
    output = subprocess.check_output([program, "100", "reference"], text=True)
    faces = 0
    with (ROOT / "surface-large-reference.csv").open() as fixture:
        expected = csv.DictReader(fixture)
        actual = csv.DictReader(io.StringIO(output))
        count = 0
        for old, new in zip(expected, actual, strict=True):
            if old != new or int(new["seed"]) != count or int(new["faces"]) <= 100000:
                raise ValueError(f"Large surface mismatch at seed {count} with {old} and {new}")
            faces += int(old["faces"])
            count += 1
    if count != 100:
        raise ValueError(f"Expected 100 large models, received {count}")
    print(f"Verified {count} surfaces, {faces} faces and {3 * count} original state digests")


def check_bevel(program):
    """Compare every bevel selection, segment count and ordered property fingerprint."""
    result = subprocess.check_output([program, "full"], text=True)
    with gzip.open(ROOT / "bevel-reference.csv.gz", "rt") as fixture:
        count = 0
        for expected, actual in zip(fixture, io.StringIO(result), strict=True):
            if expected != actual:
                raise ValueError(f"Bevel mismatch for {expected.strip()} with {actual.strip()}")
            count += 1
    if count != 17075:
        raise ValueError(f"Incomplete bevel suite with {count} results")
    print(f"Verified {count} bevels including all nonempty cube selections and 1 to 128 segments")


def check_solidify(program):
    """Check all four states against the independent Layer3D float32 stream."""
    from solidify import STREAMS, verify

    for stream in STREAMS:
        verify(program, stream)
    print("Verified 1000 original solidify cases and 8 large polygons with both offsets")


def check_voxels(program):
    """Check all counts, printed volumes and point multisets up to float rounding."""
    def vertices(row):
        return Counter(tuple(map(float, point.split(","))) for point in row[9:])

    actual = subprocess.check_output([program], text=True).splitlines()
    maximum = 0.0
    changed = 0
    volume_changes = 0
    volume_maximum = 0.0
    with gzip.open(ROOT / "voxel-reference.txt.gz", "rt") as reference:
        for index, (old, new) in enumerate(zip(reference, actual, strict=True)):
            first, second = old.split(), new.split()
            if first[:8] != second[:8] or len(first) != len(second):
                raise ValueError(f"Voxel shape or count mismatch in case {index}")
            delta = abs(float(first[8]) - float(second[8]))
            if not math.isfinite(delta) or delta > 5e-10:
                raise ValueError(f"Voxel volume mismatch in case {index} by {delta}")
            volume_changes += delta != 0
            volume_maximum = max(volume_maximum, delta)
            if first == second:
                continue

            # A rounding change can reorder vertices sharing the same leading coordinate.
            left, right = vertices(first), vertices(second)
            remaining = list((right - left).elements())
            for point in (left - right).elements():
                other = min(remaining, key=lambda p: math.dist(point, p))
                remaining.remove(other)
                error = math.dist(point, other)
                if not math.isfinite(error) or error > 1e-7:
                    raise ValueError(f"Voxel case {index} differs at {point} by {error}")
                changed += 1
                maximum = max(maximum, error)
            if remaining:
                raise ValueError(f"Extra vertices in voxel case {index}")
    print(f"Verified {len(actual)} voxel cases, {changed} rounded points, maximum {maximum:.9g}, "
          f"{volume_changes} rounded volumes, maximum {volume_maximum:.9g}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("program", type=Path, help="Corpus executable, or binary folder for operators")
    parser.add_argument("--report", type=Path, help="Write the per-operator CSV after all checks pass")
    parser.add_argument("suite", choices=["boolean", "stress", "basic", "wide", "dense", "heavy",
                                          "voxel", "subdivision", "tessellation", "surface", "bevel", "large", "lathe", "refinement", "solidify", "operators"])
    options = parser.parse_args()
    executable = options.program.resolve(strict=True)
    if options.suite in ("subdivision", "tessellation"):
        check_geometry(executable, options.suite)
    elif options.suite == "refinement":
        check_refinement(executable)
    elif options.suite == "lathe":
        check_lathe(executable)
    elif options.suite == "large":
        check_large(executable)
    elif options.suite == "bevel":
        check_bevel(executable)
    elif options.suite == "solidify":
        check_solidify(executable)
    elif options.suite == "surface":
        check_surface(executable)
    elif options.suite == "operators":
        check_operators(executable, options.report)
    elif options.suite == "voxel":
        check_voxels(executable)
    elif options.suite == "boolean":
        check_boolean(executable)
    elif options.suite == "stress":
        check_stress(executable)
    else:
        check_uv(executable, options.suite)
