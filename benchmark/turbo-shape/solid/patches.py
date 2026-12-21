"""Compare native tensor-face trim nodes, shell properties and timed STEP construction."""

import argparse
import itertools
import json
import math
from pathlib import Path
import random
import re
import statistics
import subprocess
import tempfile

from roofs import cylinder_fields


SEED = 192011
SAMPLES = ("ruled-spline-patch-reparametrised.step", "rounded-cube-conic-corners.step")


def run(program, command, path, *args):
    """Run one side in a separate process. No shared parser or geometry library."""
    return subprocess.check_output([program, command, path, *map(str, args)], text=True)


def keys(record):
    """Use spatial endpoints since the two implementations may number edges differently."""
    sides = {}
    for face, patch in enumerate(record["faces"]):
        if patch["surface"]["kind"] not in ("spline", "rational_spline", "cylinder"):
            continue
        for loop in patch["loops"]:
            for use in loop["edges"]:
                edge = record["edges"][use["edge"]]
                a, b = (record["vertices"][i]["point"] for i in edge["vertices"])
                pc = use["pcurve"]
                if pc["kind"] != "spline" or len(pc["knots"]) != len(pc["points"]) + 2:
                    raise ValueError("Expected a linear native pcurve")
                nodes = list(zip(pc["knots"][1:-1], pc["points"]))
                key = (face, *sorted((tuple(a), tuple(b))))
                if key in sides:
                    raise ValueError(("Duplicate side", key))
                sides[key] = (a, nodes, edge["tolerance"])
    return sides


def check(value, limit, label):
    """Never mark an unmeasured or out-of-tolerance result as a match."""
    if not math.isfinite(value) or abs(value) > limit:
        raise ValueError((label, value, limit))


def native_geometry(record):
    """Compare native faces and directed rings with cyclic and index renumbering removed."""
    regions = []
    for face in record["faces"]:
        loops = []
        for loop in face["loops"]:
            ring = []
            for use in loop["edges"]:
                edge = record["edges"][use["edge"]]
                start, end = [tuple(record["vertices"][i]["point"]) for i in edge["vertices"]]
                if not use["forward"]:
                    start, end = end, start
                shape = edge["curve"] if edge["curve"]["kind"] != "line" else None
                ring.append((start, end, edge["interval"], edge["tolerance"], shape))
            first = min(range(len(ring)), key=lambda i: ring[i][:2])
            loops.append(ring[first:] + ring[:first])
        regions.append((face["surface"], face["domain"], loops))
    return regions, keys(record)


def compare(reference, candidate, source, *, dense=False, original=None):
    """Compare the STEP record before repair and the prepared kernel trims after repair."""
    upstream = json.loads(run(reference, "--patch-record", source))
    raw = keys(upstream["record"])
    prepared = keys(upstream["prepared"])
    if not prepared or raw.keys() != prepared.keys():
        raise ValueError("Missing or changed tensor-side topology")
    if original:
        baseline = json.loads(run(reference, "--patch-record", original))
        for key in ("record", "prepared"):
            if any(f["surface"]["kind"] == "cylinder" for f in baseline[key]["faces"]):
                if baseline[key] != upstream[key]:
                    raise ValueError(("Changed STEP cylinder record", key, source))
            if native_geometry(baseline[key]) != native_geometry(upstream[key]):
                raise ValueError(("Changed native geometry after STEP export", key, source))
    lines = run(candidate, "--patch-dense" if dense else "--patch-record", source).splitlines()
    mass = lines.pop(0).split()
    if mass[0] != "mass" or len(mass) != 7:
        raise ValueError(mass)
    values = list(map(float, mass[1:]))
    errors = dict(area_mm2=abs(values[0] - upstream["area"]),
                  volume_mm3=abs(values[1] - upstream["volume"]),
                  centroid_mm=math.dist(values[2:5], upstream["centroid"]),
                  inspection_gap_mm=abs(values[5] - upstream["prepared_gap"]))
    for name, error in errors.items():
        check(error, 1e-9 if name.endswith("_mm") else 1e-8, name)
    tensor, *entries = lines.pop(0).split()
    faces, *areas = lines.pop(0).split()
    expected = [x for row in upstream["inertia"] for x in row]
    if tensor != "inertia" or len(entries) != 9 or len(expected) != 9:
        raise ValueError(("Incomplete inertia", source))
    if faces != "areas" or len(areas) != len(upstream["face_areas"]):
        raise ValueError(("Incomplete face areas", source))
    if not all(math.isfinite(float(n)) for n in entries + areas):
        raise ValueError(("Nonfinite surface integral", source))
    check(math.fsum(map(float, areas)) - values[0], 1e-8, "sum of face areas")
    errors["face_area_mm2"] = max(abs(float(x) - y) for x, y in zip(areas, upstream["face_areas"]))
    errors["inertia_mm5"] = max(abs(float(x) - y) for x, y in zip(entries, expected))
    check(errors["face_area_mm2"], 1e-8, "face area")
    for actual, value in zip(entries, expected):
        check(float(actual) - value, 1e-7 + 1e-10 * abs(value), "inertia component")
    errors.update(parameter=0., uv=0., edge_tolerance_mm=0.)
    count = 0
    repairs = 0
    meshes = []
    worst_gap = 0.
    walls = {i: cylinder_fields(w) for i, w in enumerate(upstream["cylinders"]) if w}
    for line in lines:
        name, *numbers = line.split()
        if not all(math.isfinite(float(n)) for n in numbers):
            raise ValueError(("Nonfinite geometry", source))
        if name == "cylinder":
            wall = walls.pop(int(numbers[0]))
            if len(numbers) != 12:
                raise ValueError(("Incomplete cylinder", source))
            for j, (s, v) in enumerate(zip(numbers[1:], wall)):
                difference = abs(float(s) - v)
                check(difference, 1e-9 if j < 9 else 0., "cylinder query")
                label = "axis_direction" if 3 <= j < 6 else "orientation" if j >= 9 else "cylinder_mm"
                errors[label] = max(errors.get(label, 0.), difference)
            continue
        if name == "mesh":
            budget, size, actual, volume = map(float, numbers)
            if not (size.is_integer() and size > 0 and actual >= 0 and volume > 0):
                raise ValueError(("Invalid render mesh", source, numbers))
            check(actual, budget, "packing and sampling")
            check(volume - upstream["volume"], budget * upstream["area"], "mesh volume")
            meshes.append(dict(tolerance_mm=budget, triangles=int(size), sampled_mm=actual,
                               volume_mm3=volume))
            continue
        if name != "side":
            raise ValueError(name)
        face, *rest = map(float, numbers)
        a, b = tuple(rest[:3]), tuple(rest[3:6])
        key = (int(face), *sorted((a, b)))
        start, nodes, _ = prepared.pop(key)
        _, old, allowance = raw.pop(key)
        repairs += int(nodes != old)
        tol, gap, size = rest[6:9]
        errors["edge_tolerance_mm"] = max(errors["edge_tolerance_mm"], abs(allowance - tol))
        if gap < 0. or tol < 0.:
            raise ValueError(("Negative gap or tolerance", source))
        worst_gap = max(worst_gap, gap)
        check(gap, tol, "edge lift")
        if len(nodes) != size or len(rest) != 9 + 3 * size:
            raise ValueError(("node count", key, len(nodes), size))
        if tuple(start) != a:
            total = nodes[0][0] + nodes[-1][0]
            nodes = [(total - t, point) for t, point in reversed(nodes)]
        for i, (t, point) in enumerate(nodes):
            k, u, v = rest[9 + 3 * i:12 + 3 * i]
            errors["parameter"] = max(errors["parameter"], abs(t - k))
            errors["uv"] = max(errors["uv"], math.dist(point, (u, v)))
            count += 1
    expected = [.125, .01, .002]
    if dense:
        expected.extend([.001, .0005, .00025])
        if not meshes or meshes[-1]["triangles"] <= 100000:
            raise ValueError(("Fine tessellation did not exercise the high-density path", source))
    if walls or prepared or raw or [m["tolerance_mm"] for m in meshes] != expected:
        raise ValueError(("Incomplete coverage", source))
    for name in ("parameter", "uv", "edge_tolerance_mm"):
        check(errors[name], 1e-9, name)
    return dict(faces=len(areas), sides=len(keys(upstream["record"])), nodes=count,
                repaired_sides=repairs,
                source_gap_mm=upstream["gap"], prepared_gap_mm=upstream["prepared_gap"],
                max_sampled_gap_mm=worst_gap, errors=errors, meshes=meshes)


def rotations(count):
    """Yield the 24 proper axis permutations, then reproducible uniform unit quaternions."""
    for axes in itertools.permutations(range(3)):
        inversions = sum(a > b for i, a in enumerate(axes) for b in axes[i + 1:])
        for signs in itertools.product((-1, 1), repeat=3):
            if math.prod(signs) == (-1) ** inversions:
                yield [[sign if j == i else 0 for j in range(3)] for i, sign in zip(axes, signs)]
    rng = random.Random(SEED)
    for _ in range(count):
        q = [rng.gauss(0., 1.) for _ in range(4)]
        norm = math.sqrt(sum(value * value for value in q))
        w, x, y, z = [value / norm for value in q]
        yield [[1 - 2 * (y*y + z*z), 2 * (x*y - z*w), 2 * (x*z + y*w)],
               [2 * (x*y + z*w), 1 - 2 * (x*x + z*z), 2 * (y*z - x*w)],
               [2 * (x*z - y*w), 2 * (y*z + x*w), 1 - 2 * (x*x + y*y)]]


def rotate_cases(reference, candidate, source, target, extra):
    """Compare both kernels after the very same rigid motion of every coordinate triple."""
    triples = re.compile(r"((?:DIRECTION|CARTESIAN_POINT)\('',\()([^()]+)\)\)")
    data = source.read_text(encoding="utf8")
    if len(triples.findall(data)) != data.count("CARTESIAN_POINT(") + data.count("DIRECTION("):
        raise ValueError(("Unexpected coordinate syntax", source))
    maxima = {}
    repairs = {}
    for index, matrix in enumerate(rotations(extra)):
        def rotate(match):
            point = list(map(float, match[2].split(",")))
            if len(point) != 3:
                raise ValueError(("Expected a 3D coordinate", match[0]))
            result = (sum(p * s for p, s in zip(point, axis)) for axis in matrix)
            return match[1] + ",".join(str(value).upper() for value in result) + "))"

        target.write_text(triples.sub(rotate, data), encoding="utf8")
        try:
            row = compare(reference, candidate, target)
        except (ValueError, KeyError, subprocess.CalledProcessError) as error:
            raise ValueError((source, index, matrix)) from error
        key = str(row["repaired_sides"])
        repairs[key] = repairs.get(key, 0) + 1
        for name, value in row["errors"].items():
            maxima[name] = max(maxima.get(name, 0.), value)
    if sum(repairs.values()) != 24 + extra:
        raise ValueError("Incomplete rotation coverage")
    return dict(count=24 + extra, axis_permutations=24, random_rotations=extra, seed=SEED,
                repaired_side_counts=repairs, max_errors=maxima)


def seam_cases(reference, candidate, source, work):
    """Check independent encodings and malformed trims of the pinned seam fixture."""
    original = source.read_text(encoding="utf8")

    def change(text, before, after):
        if text.count(before) != 1:
            raise ValueError(("Review STEP input", before))
        return text.replace(before, after)

    def edge_sense(text):
        text = change(text, "#7,#9,#23,.T.", "#9,#7,#23,.F.")
        return change(change(text, "#34,.F.", "#34,.T."), "*,*,#34,.T.);\n#68",
                      "*,*,#34,.F.);\n#68")

    def reverse_bound(text):
        text = change(text, "#57,#58", "#58,#57")
        for a in ("#34", "#35"):
            text = change(text, a + ",.F.", a + ",.T.")
        return change(text, "#59,.T.", "#59,.F.")

    arcs = re.sub(r"^#23 = .*", "#23 = CIRCLE('',#49,1.);", original, flags=re.M)
    arcs = re.sub(r"^#33 = .*", "#33 = CIRCLE('',#53,1.);", arcs, flags=re.M)
    if arcs.count("CIRCLE('',") != 2:
        raise ValueError("Missing native rim test")
    variants = {
        "circle": arcs,
        "reverse_edge_and_uses": edge_sense(original),
        "reverse_cap_and_bound": reverse_bound(original),
        "cycle_wall": change(original, "#67,#68,#69,#70", "#69,#70,#67,#68"),
        "cycle_cap": change(original, "#62,#63", "#63,#62"),
        "rescale_generator": change(original, "#38,1.", "#38,2."),
    }
    spline = next(row for row in original.splitlines() if row.startswith("#23 = "))
    damaged = {
        "coincident_arcs": ("#9,#7,#23,.T.", "#9,#7,#23,.F."),
        "collapsed_endpoints": ("#7,#9,#23,.T.", "#7,#7,#23,.T."),
        "reused_edge": ("*,*,#35,.F.", "*,*,#34,.F."),
        "duplicate_use": ("#57,#58", "#57,#57"),
        "open_rim": ("#57,#58", "#57"),
        "backward_cap": ("#59,.T.", "#59,.F."),
        "reversed_wall": ("#72),#56,.T.", "#72),#56,.F."),
        "repeated_vertex": ("#67,#68,#69,#70", "#67,#68,#69,#68"),
        "off_surface": ("#49,1.", "#49,1.25"),
        "nonpositive_radius": ("#49,1.", "#49,0."),
        "missing_wall": ("#61,#66,#73,#80", "#61,#66,#73"),
        "wrong_seam_control": ("#15 = CARTESIAN_POINT('',(1.0,1.0,0.0))",
                               "#15 = CARTESIAN_POINT('',(1.1,1.0,0.0))"),
        "reversed_generator": ("#38 = DIRECTION('',(0.0,0.0,1.0))",
                               "#38 = DIRECTION('',(0.0,0.0,-1.0))"),
        "collapsed_span": ("#14,#15,#16", "#14,#15,#15"),
        "negative_weight": (spline, change(spline, "((1,0.7071067811865476,1,0.", "((1,-0.7071067811865476,1,0.")),
    }
    path, copy = work / "variant.step", work / "copy.step"
    maxima = [0.] * 8
    values = [6 * math.pi, 2 * math.pi, -1., -1., 0., 1., 1., 2.]
    for name, data in variants.items():
        path.write_text(data, encoding="utf8")
        fields = run(candidate, "--inspect-step", path, copy).splitlines()
        if len(fields) != 2 or fields[0] != "ok 1 0":
            raise ValueError(name)
        rows = [fields[1], *(run(reference, "--measure-step", item) for item in (path, copy))]
        for row in rows:
            cells = row.split()
            if cells[:4] != ["body", "4", "6", "4"] or len(cells) != 4 + len(values):
                raise ValueError((name, cells))
            for j, (s, v) in enumerate(zip(cells[4:], values)):
                delta = abs(float(s) - v)
                check(delta, 1.e-8, name)
                maxima[j] = max(maxima[j], delta)
    for name, (before, after) in damaged.items():
        path.write_text(change(original, before, after), encoding="utf8")
        status = run(candidate, "--inspect-step", path).strip()
        if status not in ("invalid 0 0", "unsupported 0 0"):
            raise ValueError((name, status))
    return dict(accepted=list(variants), rejected=list(damaged), area_mm2=maxima[0],
                volume_mm3=maxima[1], bounds_mm=max(maxima[2:]))


def timing(reference, candidate, source, n, *, assembly=False):
    """Alternate the process order, keeping file access and one warmup outside the timer."""
    rust, cpp = [], []
    for i in range(5):
        runs = [(reference, rust), (candidate, cpp)]
        checks = []
        for program, times in (runs if i % 2 == 0 else reversed(runs)):
            task = "--assembly-time" if assembly else "--patch-time"
            elapsed, checksum = map(float, run(program, task, source, n).split())
            if not (math.isfinite(elapsed) and elapsed > 0.):
                raise ValueError(elapsed)
            times.append(elapsed)
            checks.append(checksum)
        check(checks[0] - checks[1], 1e-6 if assembly else 1e-8, "timed output")
    return dict(iterations=n, rust_ms=rust, cpp_ms=cpp,
                ratio=statistics.median(rust) / statistics.median(cpp))


def main():
    """Run original documents and exact C++ exports through both kernels."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("solidcore", type=Path)
    parser.add_argument("reference", type=Path)
    parser.add_argument("candidate", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--iterations", type=int, default=0)
    parser.add_argument("--rotations", action="store_true")
    parser.add_argument("--cylinder", action="store_true", help="Check the closed spline seam fixture")
    parser.add_argument("--random-rotations", type=int, default=0,
                        help="Number of additional random orientations per model")
    args = parser.parse_args()
    if args.random_rotations < 0 or args.iterations < 0:
        parser.error("Counts must be non-negative")
    results = {}
    with tempfile.TemporaryDirectory() as work:
        for name in (("closed-spline-cylinder.step",) if args.cylinder else SAMPLES):
            source = args.solidcore / "crates/solidcore-step/tests/fixtures" / name
            exported = Path(work) / name
            run(args.candidate, "--inspect-step", source, exported)
            row = dict(original=compare(args.reference, args.candidate, source, dense=not args.cylinder),
                       exported=compare(args.reference, args.candidate, exported,
                                        dense=not args.cylinder, original=source),
                       native_roundtrip=True)
            if args.rotations or args.random_rotations:
                row["rotations"] = rotate_cases(args.reference, args.candidate, source,
                                                Path(work) / "rotated.step", args.random_rotations)
            if args.cylinder:
                row["seam_cases"] = seam_cases(args.reference, args.candidate, source, Path(work))
            if args.iterations > 0:
                row["timing"] = timing(args.reference, args.candidate, source, args.iterations)
            results[name] = row
            print(name, row["original"]["nodes"], "nodes", row["original"]["errors"])
    args.output.write_text(json.dumps(results, indent=2, allow_nan=False) + "\n", encoding="utf8")


if __name__ == "__main__":
    main()
