"""Keep full SolidCore STEP regressions separate from generated profiles and selected roots."""

import argparse
import csv
import hashlib
import json
import math
from pathlib import Path
import re
import subprocess
import tempfile

import fillets
import walls


TAPER = "stepped_tapered_hole.step"
ASSEMBLY = "assembly_extract.stp"
PATCHES = {*walls.FILES, ASSEMBLY, TAPER, "closed-spline-cylinder.step", "ruled-spline-patch-reparametrised.step",
           "rounded-cube-conic-corners.step"}


def inspect(program, path, *extra):
    """Ask one executable for its independent assessment of the original file."""
    lines = subprocess.check_output([program, "--inspect-step", path, *extra], text=True)
    return lines.splitlines()[0].split()


def measures(program, *args):
    """Read one unrounded measurement per body or sheet."""
    raw = subprocess.check_output([program, *args], text=True)
    rows = [line.split() for line in raw.splitlines()]
    if args[0] == "--inspect-step":
        status, solids, sheets = rows.pop(0)
        if status != "ok" or len(rows) != int(solids) + int(sheets):
            raise ValueError((args, status, solids, sheets))
    if not rows or any(len(row) != 12 for row in rows):
        raise ValueError(args)
    return rows


def compare(expected, actual, *, split=None):
    """Compare root role, V/E/F, area, volume and both tight bounds."""
    if len(expected) != len(actual):
        raise ValueError((len(expected), len(actual)))
    maxima = [0.] * 8
    for i, (a, b) in enumerate(zip(expected, actual)):
        if split == ASSEMBLY and i == 0:
            # A closed circle above two unequal arcs gains three vertices in total,
            # three rim segments and two generators. The bracket stays unchanged.
            if (len(expected) != 2 or a[:4] != ["body", "3", "4", "3"] or
                    b[:4] != ["body", "6", "9", "5"]):
                raise ValueError(("Unexpected washer split", i, a, b))
        elif split == TAPER:
            # Four closed rims gain one vertex and edge each. Two full conical walls
            # gain one generator and one face each; the two sets must match exactly.
            if (len(expected) != 1 or a[:4] != ["body", "12", "18", "10"] or
                    b[:4] != ["body", "16", "24", "12"]):
                raise ValueError(("Unexpected split", i, a, b))
        elif a[:4] != b[:4]:
            raise ValueError((i, a, b))
        for j, (x, y) in enumerate(zip(map(float, a[4:]), map(float, b[4:]))):
            if not (math.isfinite(x) and math.isfinite(y) and
                    math.isclose(x, y, abs_tol=1e-8, rel_tol=1e-10)):
                raise ValueError((i, j, a, b))
            maxima[j] = max(maxima[j], abs(x - y))
    return [maxima[0], maxima[1], max(maxima[2:])]


def exchange(reference, candidate, source, output):
    """Check the source and the re-export with the original kernel."""
    values = measures(candidate, "--inspect-step", source, output)
    original = measures(reference, "--measure-step", source)
    reread = measures(reference, "--measure-step", output)
    split = source.name
    return [max(pair) for pair in zip(compare(original, values, split=split),
                                      compare(original, reread, split=split),
                                      compare(values, reread))]


def stress_sheets(reference, candidate, base, batches):
    """Exercise independent disk and annulus roots with different seam rotations."""
    source, output = base / "sheets.step", base / "second.step"
    rows = []
    for batch in range(batches):
        expected = measures(candidate, "--sheets", source, str(batch))
        if (len(expected) != 1024 or
                any(row[:4] != ["sheet", str(1 + i % 2), str(1 + i % 2), "1"]
                    for i, row in enumerate(expected))):
            raise ValueError("Incomplete generated sheets")
        restored = measures(candidate, "--inspect-step", source, output)
        errors = [
            compare(expected, restored),
            compare(expected, measures(reference, "--measure-step", source)),
            compare(expected, measures(reference, "--measure-step", output)),
        ]
        rows.append({"batch": batch, "max_area_mm2": max(e[0] for e in errors),
                     "max_bound_mm": max(e[2] for e in errors)})
    return {"sheets": batches * 1024, "max_area_mm2": max(r["max_area_mm2"] for r in rows),
            "max_bound_mm": max(r["max_bound_mm"] for r in rows), "runs": rows}


def isolated(tetra, reference, candidate):
    """Extract the one closed product without treating it as a successful full-file read."""
    data = tetra.read_bytes()
    # The referenced fixture has a second representation for a free disk.
    data, removed = re.subn(rb"^#(?:11[0-9]|12[012]|205)=.*\n", b"", data, flags=re.M)
    if removed != 14 or data.count(b"MANIFOLD_SOLID_BREP(") != 1 or b"OPEN_SHELL" in data:
        raise ValueError("Review the two-root STEP fixture")
    with tempfile.TemporaryDirectory() as temporary:
        base = Path(temporary)
        product = base / "tetra.stp"
        product.write_bytes(data)
        expected = [["body", "4", "6", "4", str(150. + 50. * math.sqrt(3.)), str(1000. / 6.),
                     "0", "0", "0", "10", "10", "10"]]
        compare(expected, measures(reference, "--measure-step", product))
        print("Isolated tetrahedron errors", exchange(reference, candidate, product, base / "out.step"))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("solidcore", type=Path)
    parser.add_argument("reference", type=Path)
    parser.add_argument("candidate", type=Path)
    parser.add_argument("report", type=Path)
    parser.add_argument("--sheet-report", type=Path)
    parser.add_argument("--batches", type=int, choices=range(1, 101), default=100)
    args = parser.parse_args()
    rows = []
    for source in sorted(args.solidcore.rglob("*")):
        if source.suffix.lower() not in {".step", ".stp"} or not source.is_file():
            continue
        key = source.relative_to(args.solidcore)
        if key.parts[0] != "crates":
            continue
        solids, sheets, failures = inspect(args.reference, source)
        fit_counts = subprocess.check_output(
            [args.reference, "--inspect-fitted", source], text=True).split()
        if len(fit_counts) != 3 or not all(v.isdigit() for v in fit_counts):
            raise ValueError(("invalid fitted reference report", key))
        status, accepted, sheet_count = inspect(args.candidate, source)
        errors = ["", "", ""]
        oracle, fitted = "", ""
        if source.name in walls.FILES:
            # Keep the actual simple reader counts. The upstream regression
            # supplies the missing pcurve fitter explicitly on both files.
            plain = ("1", "0", "0") if source.name == walls.COARSE else ("0", "0", "1")
            if fit_counts != ["1", "0", "0"]:
                raise ValueError(("lost fitted trim", key))
            if (solids, sheets, failures) != plain or (status, accepted, sheet_count) != ("ok", "1", "0"):
                raise ValueError(("unexpected raw trim reader result", key))
            with tempfile.TemporaryDirectory() as temporary:
                output = Path(temporary) / "out.step"
                report = walls.measure(args.reference, args.candidate, source, output, source.name, True)
                metrics = report["errors"]
                errors = [metrics["original_area_mm2"], metrics["volume_mm3"], metrics["bounds_mm"]]
                oracle, fitted = "read_solids_with", metrics["fitted_area_mm2"]
                if source.name == walls.COARSE:
                    compare(measures(args.reference, "--measure-step", source),
                            measures(args.reference, "--measure-step", output))
        elif source.name == fillets.FILE:
            if ((solids, sheets, failures) != ("0", "0", "1") or fit_counts != ["1", "0", "0"]
                    or (status, accepted, sheet_count) != ("ok", "1", "0")):
                raise ValueError(("unexpected fillet result", key))
            with tempfile.TemporaryDirectory() as temporary:
                report = fillets.compare(args.reference, args.candidate, source, Path(temporary) / "out.step")
                errors = [report["errors"][k] for k in ("area_mm2", "volume_mm3", "bounds_mm")]
                oracle, fitted = "read_solids_with", errors[0]
        elif source.name == "rod_doubled_edge.step":
            if fit_counts != ["0", "0", "1"] or (status, accepted, sheet_count) != ("invalid", "0", "0"):
                raise ValueError(("unpaired edge", key))
        elif status == "ok":
            oracle = "read_solids"
            if failures != "0" or (solids, sheets) != (accepted, sheet_count):
                raise ValueError(f"Different set of roots in {key}")
            with tempfile.TemporaryDirectory() as temporary:
                errors = exchange(args.reference, args.candidate, source, Path(temporary) / "out.step")
        elif source.name in PATCHES or (sheets != "0" and failures == "0"):
            raise ValueError(f"Lost a previously supported STEP file {key}")
        rows.append((key.as_posix(), hashlib.sha256(source.read_bytes()).hexdigest(),
                     solids, sheets, failures, status, accepted, sheet_count, *errors, oracle, fitted, *fit_counts))
    if len(rows) != 12:
        raise ValueError(f"Unexpected fixture count {len(rows)}")
    isolated(args.solidcore / "crates/solidcore-step-export/src/tetra_disk.stp",
             args.reference, args.candidate)
    if args.sheet_report:
        with tempfile.TemporaryDirectory() as temporary:
            report = stress_sheets(args.reference, args.candidate, Path(temporary), args.batches)
        args.sheet_report.write_text(json.dumps(report, indent=2) + "\n", encoding="utf8")
        print("Generated sheets", {k: v for k, v in report.items() if k != "runs"})
    with args.report.open("w", newline="", encoding="utf8") as stream:
        writer = csv.writer(stream, lineterminator="\n")
        writer.writerow(("source", "sha256", "rust_solids", "rust_sheets", "rust_rejected_roots",
                         "cpp_whole_file", "cpp_solids", "cpp_sheets", "max_area_mm2",
                         "max_volume_mm3", "max_bound_mm", "reference_reader", "fitted_area_mm2",
                         "fitted_solids", "fitted_sheets", "fitted_rejected_roots"))
        writer.writerows(rows)
    print(len(rows), "full files,", sum(row[5] == "ok" for row in rows), "accepted")


if __name__ == "__main__":
    main()
