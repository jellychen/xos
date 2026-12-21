"""Compare periodic cone trims, approximate pcurves and independent wall integrals."""

import argparse
from bisect import bisect_right
import json
import math
from pathlib import Path
import re
import statistics
import tempfile

from patches import SEED, check, rotations, run
from tapers import difference, rotated


COARSE = "cone-wall-starting-at-a-vertex-coarse-tolerance.step"
BULGE = "cone-wall-side-edge-bulging-into-its-gap.step"
FILES = (COARSE, BULGE)
UNCERTAINTY = re.compile(r"UNCERTAINTY_MEASURE_WITH_UNIT\(LENGTH_MEASURE\(([^)]+)\)")


def precise(source, destination):
    """Make a separate tight-context measurement while leaving the original file untouched."""
    text, count = UNCERTAINTY.subn(lambda m: m[0].replace(m[1], "1.E-7"), source.read_text())
    if count != 1:
        raise ValueError("Review fixture uncertainties")
    destination.write_text(text)
    return destination


def oracle(program, source):
    """Run upstream read_solids_with and its own topology test's trim fitter."""
    result = json.loads(run(program, "--fitted-record", source))
    for label in ("record", "prepared"):
        body = result[label]
        if [len(body[k]) for k in ("vertices", "edges", "faces", "shells")] != [4, 6, 4, 1]:
            raise ValueError(("changed topology", source, label))
        if any(len({use["face"] for use in edge["uses"]}) != 2 for edge in body["edges"]):
            raise ValueError(("unpaired or self-incident edge", source))
        if body["faces"][0]["surface"]["kind"] != "cone":
            raise ValueError(("lost support", source))
    return result


def sample(curve, t):
    """Independent cubic de Boor evaluation for the two unweighted STEP rails."""
    knots = curve["knots"]
    points = curve["points"]
    if curve["kind"] != "spline" or len(knots) != len(points) + 4:
        raise ValueError("Review rail geometry")
    i = min(len(points) - 1, bisect_right(knots, t) - 1)
    row = points[i - 3:i + 1]
    for r in range(1, 4):
        for j in range(3, r - 1, -1):
            a = knots[i - 3 + j]
            f = (t - a) / (knots[i + 1 + j - r] - a)
            row[j] = [(1. - f) * p + f * q for p, q in zip(row[j-1], row[j])]
    return row[3]


def integrate(record):
    """Integrate the actual swept angle in physical coordinates without using either UV curve."""
    face = record["faces"][0]
    uses = face["loops"][0]["edges"]
    rails = [record["edges"][uses[k]["edge"]]["curve"] for k in (1, 3)]
    angle = face["surface"]["half_angle"]
    radius = face["surface"]["radius_at_origin"]

    def integrand(t):
        (x, y, z), (u, v, w) = (sample(c, t) for c in rails)
        check(z - w, 1e-10, "equal axial stations")
        check(z - (11.734899063 - 22*t), 1e-9, "linear heights")
        sweep = (math.atan2(-y, x) - math.atan2(-v, u)) % math.tau
        return sweep * (radius - z * math.tan(angle)) / math.cos(angle)

    def simpson(n):
        return 22. / (3*n) * math.fsum(integrand(i/n) * (1 if i in (0, n) else 4 if i%2 else 2)
                                        for i in range(n+1))

    coarse, fine = simpson(1000), simpson(2000)
    check(coarse - fine, 1e-9, "independent quadrature convergence")
    return fine


def profile(candidate, source, dense):
    """Exercise all trim queries, packed welds, per-face labels and signed mesh volume."""
    rows = run(candidate, "--patch-dense" if dense else "--patch-record", source).splitlines()
    props = [list(map(float, row.split()[1:])) for row in rows[:3]]
    sides = [row.split() for row in rows if row.startswith("side ")]
    grids = [list(map(float, row.split()[1:])) for row in rows if row.startswith("mesh ")]
    if len(sides) != 8 or len(grids) != (6 if dense else 3):
        raise ValueError(("incomplete trim results", source))
    limits = [float(s[i]) for s in sides if s[1] == "0" for i in range(12, len(s), 3)]
    margin = min(min(limits), math.tau-max(limits))
    if margin < .1:
        raise ValueError(("near seam", source, margin))
    return *props, max(float(s[9]) for s in sides), margin, grids


def measure(reference, candidate, source, destination, name, dense=False):
    """Compare unchanged inputs, exported B-reps and stricter fits independently."""
    written = run(candidate, "--inspect-step", source, destination).splitlines()
    saved = run(candidate, "--inspect-step", destination, destination.with_suffix(".again.step")).splitlines()
    for lines in (written, saved):
        if len(lines) != 2 or lines[0] != "ok 1 0" or lines[1].split()[:4] != ["body", "4", "6", "4"]:
            raise ValueError(("incomplete exchange", source, lines))
    fields = list(map(float, written[1].split()[4:]))
    check(difference(fields, list(map(float, saved[1].split()[4:]))), 1e-8, "C++ reimport")
    before, after = [float(UNCERTAINTY.search(p.read_text())[1]) for p in (source, destination)]
    if before != after:
        raise ValueError(("changed uncertainty", before, after))
    raw = oracle(reference, source)
    exported = oracle(reference, destination)
    fitted = (oracle(reference, precise(source, destination.with_suffix(".tight.step")))
              if name == COARSE else raw)
    restored = (oracle(reference, precise(destination, destination.with_suffix(".restored.step")))
                if name == COARSE else exported)
    values, tensor, faces, gap, margin, grids = profile(candidate, source, dense)
    area, volume, *rest = values
    differences = {}
    for r in (raw, exported, fitted, restored):
        for k, value, limit in (
            ("volume_mm3", abs(volume-r["volume"]), 1e-7),
            ("center_mm", difference(rest[:3], r["centroid"]), 1e-8),
            ("inertia_mm5", difference(tensor, sum(r["inertia"], [])), 1e-5),
            ("bounds_mm", difference(fields[2:], sum(r["bounds"], [])), 1e-8),
            ("other_faces_mm2", difference(faces[1:], r["face_areas"][1:]), 1e-8),
        ):
            check(value, limit, k)
            differences[k] = max(value, differences.get(k, 0.))
    differences["original_area_mm2"] = abs(raw["area"]-area)
    differences["fitted_area_mm2"] = max(abs(fitted["area"]-area), difference(faces, fitted["face_areas"]))
    differences["export_area_mm2"] = abs(raw["area"]-exported["area"])
    differences["fitted_export_mm2"] = abs(fitted["area"]-restored["area"])
    check(differences["fitted_export_mm2"], 1.e-7, "changed fitted area in Rust")
    # A coarse context permits a straight pcurve. Report changes separately and
    # verify they are confined to this face and bounded by the measured rail gaps.
    for result in (raw, exported):
        check(area-result["area"], 2 * 22. * result["gap"] + 1e-7, "original wall area")
        check((area-result["area"])-(faces[0]-result["face_areas"][0]),1e-8,"wall only")
    check(differences["fitted_area_mm2"], 1.e-7, "fitted area")
    check(gap, 1e-8 if name == COARSE else .0001, "sampled trim gap")
    report = dict(area_mm2=area, volume_mm3=volume, sampled_gap_mm=gap, seam_margin_rad=margin,
                  original_gap_mm=raw["gap"], fitted_gap_mm=fitted["gap"], errors=differences)
    if dense:
        independent = integrate(raw["record"])
        check(faces[0]-independent, 1e-8, "actual trimmed area")
        report.update(wall_mm2=faces[0], independent_wall_mm2=independent,
                      original_wall_mm2=raw["face_areas"][0], fitted_wall_mm2=fitted["face_areas"][0],
                      meshes=grids)
    return report


def damaged(candidate, text, source):
    """Mutate interior controls on both incident faces while keeping the endpoints fixed."""
    changes = {
        "off_axis": ("#55=CONICAL_SURFACE('',#54,6.965,", "#55=CONICAL_SURFACE('',#54,6.96,"),
        "reverse_wall": ("(#61),#55,.T.", "(#61),#55,.F."),
        "wrong_arc": ("#4,#2,#13,.T.", "#4,#2,#13,.F."),
        "missing_side": ("(#56,#57,#58,#59)", "(#56,#57,#58)"),
        "wrong_height": ("#75=CARTESIAN_POINT('',(0.,0.,-10.265100937))",
                         "#75=CARTESIAN_POINT('',(0.,0.,-10.1))"),
        "off_wall": ("-6.69608557169", "-6.79608557169"),
        "backtracking": ("2.93489906295", "10.93489906295"),
        "zero_angle": ("6.965,0.0523598775598", "6.965,0."),
        "false_rim": ("#12,6.35)", "#12,6.3)"),
    }
    for key, (before, after) in changes.items():
        if before not in text:
            raise ValueError((key, "fixture changed"))
        source.write_text(text.replace(before, after))
        if run(candidate, "--inspect-step", source).strip() not in ("invalid 0 0", "unsupported 0 0"):
            raise ValueError(("accepted damage", key))
    return list(changes)


def speed(reference, candidate, source, n, area_difference):
    """Check the full timed value, accounting for the separately measured raw pcurve area."""
    rust, cpp = [], []
    for i in range(5):
        jobs = [(reference, "--fitted-time", rust), (candidate, "--patch-time", cpp)]
        values = {}
        for exe, mode, samples in jobs[::1 if i % 2 else -1]:
            ms, value = map(float, run(exe, mode, source, n).split())
            if not math.isfinite(ms) or ms <= 0.:
                raise ValueError("timer")
            samples.append(ms)
            values[mode] = value
        check(values["--fitted-time"]-values["--patch-time"]-area_difference, 1.e-8, "checksum")
    return dict(iterations=n, rust_ms=rust, cpp_ms=cpp, ratio=statistics.median(rust)/statistics.median(cpp))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for arg in ("solidcore", "reference", "candidate", "report"):
        parser.add_argument(arg, type=Path)
    parser.add_argument("--random", type=int, default=0)
    parser.add_argument("--sweep", action="store_true")
    parser.add_argument("--iterations", type=int, default=0)
    args = parser.parse_args()
    if min(args.random, args.iterations) < 0:
        parser.error("Negative counts")
    base = args.solidcore / "crates/solidcore-step/tests/fixtures"
    results = {"seed": SEED}
    with tempfile.TemporaryDirectory() as tmp:
        source, dest = (Path(tmp)/name for name in ("source.step", "export.step"))
        for name in FILES:
            original = base / name
            text = original.read_text()
            record = measure(args.reference, args.candidate, original, dest, name, True)
            maximum = dict(record["errors"])
            minimum = record["seam_margin_rad"]

            def compare(data, index):
                nonlocal minimum
                source.write_text(data)
                try:
                    row = measure(args.reference, args.candidate, source, dest, name)
                    minimum = min(minimum, row["seam_margin_rad"])
                    for key, value in row["errors"].items():
                        maximum[key] = max(maximum[key], value)
                    check(row["area_mm2"]-record["area_mm2"], 1.e-8, "area invariance")
                    check(row["volume_mm3"]-record["volume_mm3"], 1.e-8, "volume invariance")
                except Exception as error:
                    raise ValueError((name, index)) from error

            for n, matrix in enumerate(rotations(args.random)):
                compare(rotated(text, matrix), ("rotation", n))
            angles = range(1, 360) if args.sweep else [230]
            for degrees in angles:
                angle = math.radians(degrees)
                start = "#53=DIRECTION('',(1.,0.,0.));"
                if text.count(start) != 1:
                    raise ValueError("unexpected placement")
                end = f"#53=DIRECTION('',({math.cos(angle)},{-math.sin(angle)},0.));".upper()
                compare(text.replace(start, end), ("frame", degrees))
            results[name] = dict(original=record, rotations=n+1, frame_changes=len(angles),
                                 maximum=maximum, minimum_margin_rad=minimum,
                                 rejected=damaged(args.candidate, text, source))
            print(name, n+1, len(angles), maximum, flush=True)
        if args.iterations:
            for name in FILES:
                area = results[name]["original"]["area_mm2"]
                other = oracle(args.reference, base/name)["area"]
                results[name]["timing"] = speed(args.reference, args.candidate, base/name,
                                                args.iterations, other-area)
    args.report.write_text(json.dumps(results, indent=2) + "\n")


if __name__ == "__main__":
    main()
