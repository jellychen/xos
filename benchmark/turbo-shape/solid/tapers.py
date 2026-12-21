"""Check paired conical charts against a complete unmodified SolidCore stepped-hole part."""

import argparse
import json
import math
from pathlib import Path
import re
import tempfile

from patches import SEED, check, rotations, run, timing


TAPER = "stepped_tapered_hole.step"
COORDINATE = re.compile(r"((?:DIRECTION|CARTESIAN_POINT)\('',\()([^()]+)\)\)")
RIMS = ((1.35, 1.6996340597184614, 5.), (2.65, 2.894743841809579, 3.5))


def rotated(data, matrix):
    """Rotate spatial geometry and leave all two-dimensional parameter curves intact."""
    def point(match):
        p = list(map(float, match[2].split(",")))
        if len(p) == 2:
            return match[0]
        if len(p) != 3:
            raise ValueError(match[0])
        values = [sum(a * b for a, b in zip(p, row)) for row in matrix]
        return match[1] + ",".join(str(v).upper() for v in values) + "))"

    return COORDINATE.sub(point, data)


def topology(body, split):
    """Check both pre- and post-repair incidence, native taper sizes and plane holes."""
    counts = [len(body[key]) for key in ("vertices", "edges", "faces")]
    expected = [16, 24, 12] if split else [12, 18, 10]
    if counts != expected or len(body["shells"]) != 1:
        raise ValueError(("incidence", counts))
    faces = body["faces"]
    walls = [i for i, f in enumerate(faces) if f["surface"]["kind"] == "cone"]
    if walls != ([7, 8, 10, 11] if split else [7, 9]):
        raise ValueError(("wall order", walls))
    if sum(len(f["loops"]) == 2 for f in faces) != 2:
        raise ValueError("lost annular loops")
    if split:
        uses = [[] for _ in body["edges"]]
        for index, face in enumerate(faces):
            for loop in face["loops"]:
                for use in loop["edges"]:
                    uses[use["edge"]].append(index)
        if any(len(pair) != 2 or pair[0] == pair[1] for pair in uses):
            raise ValueError("unpaired or self-incident edge")
    worst = 0.
    for j, index in enumerate(walls):
        a, b, depth = RIMS[j // 2 if split else j]
        face = faces[index]
        surface = face["surface"]
        u, (lo, hi) = face["domain"]
        check(u[1] - u[0] - (2. if split else 4.), 1.e-9, "turn")
        slope = math.tan(surface["half_angle"])
        base = surface["radius_at_origin"]
        worst = max(worst, abs(base + lo * slope - a), abs(base + hi * slope - b),
                    abs(hi - lo - depth))
    check(worst, 1.e-9, "rim dimensions")
    return worst


def grouped(areas):
    """Combine the two half-turn areas for each original full wall."""
    if len(areas) != 12:
        raise ValueError("missing face")
    return areas[:7] + [sum(areas[7:9]), areas[9], sum(areas[10:])]


def difference(left, right):
    if len(left) != len(right) or not left:
        raise ValueError("incomplete measurement")
    errors = [abs(x-y) for x, y in zip(left, right)]
    if not all(map(math.isfinite, errors)):
        raise ValueError("nonfinite measurement")
    return max(errors)


def compare(reference, candidate, source, dest, dense=False):
    """Check body, face and curve measurements before and after re-export."""
    result = run(candidate, "--inspect-step", source, dest).splitlines()
    if len(result) != 2 or result[0] != "ok 1 0" or result[1].split()[:4] != ["body", "16", "24", "12"]:
        raise ValueError(("split body", source, result))
    reloaded = run(candidate, "--inspect-step", dest, dest.with_suffix(".again.step")).splitlines()
    if len(reloaded) != 2 or reloaded[0] != "ok 1 0" or reloaded[1].split()[:4] != result[1].split()[:4]:
        raise ValueError(("lost split body", source, reloaded))
    check(difference(list(map(float, result[1].split()[4:])),
                     list(map(float, reloaded[1].split()[4:]))), 1.e-8, "C++ reimport")
    bounds = list(map(float, result[1].split()[6:]))
    raw = json.loads(run(reference, "--patch-record", source))
    output = json.loads(run(reference, "--patch-record", dest))
    rim = max(topology(record[stage], split) for stage in ("record", "prepared")
              for record, split in ((raw, False), (output, True)))
    lines = run(candidate, "--patch-dense" if dense else "--patch-record", source).splitlines()
    area, volume, x, y, z, gap = map(float, lines[0].split()[1:])
    tensor = list(map(float, lines[1].split()[1:]))
    faces = list(map(float, lines[2].split()[1:]))
    sides = [row.split() for row in lines[3:] if row.startswith("side ")]
    meshes = [row.split() for row in lines[3:] if row.startswith("mesh ")]
    if len(sides) != 16 or len(meshes) != (6 if dense else 3):
        raise ValueError("incomplete wall trims or grids")
    analytic = 9. * 24. * 18. - math.pi * sum(h * (a*a + a*b + b*b) / 3. for a, b, h in RIMS)
    errors = dict(analytic_volume_mm3=abs(volume - analytic), rim_mm=rim,
                  checked_gap_mm=gap, sampled_gap_mm=max(float(s[9]) for s in sides))
    for data in (raw, output):
        target = data["face_areas"]
        delta = dict(area_mm2=abs(area-data["area"]), volume_mm3=abs(volume-data["volume"]),
                     centroid_mm=math.dist([x,y,z], data["centroid"]),
                     inertia_mm5=difference(tensor, sum(data["inertia"], [])),
                     bounds_mm=difference(bounds, sum(data["bounds"], [])),
                     face_mm2=difference(grouped(faces) if data is raw else faces, target))
        for key, value in delta.items():
            errors[key] = max(errors.get(key, 0.), value)
    for key, value in errors.items():
        check(value, 1.e-7 if key == "inertia_mm5" else 1.e-8, key)
    grids = [dict(tolerance_mm=float(t), triangles=int(n), sampled_mm=float(e), volume_mm3=float(v))
             for _, t, n, e, v in meshes]
    return errors, grids


def variants(reference, candidate, data, source, dest):
    """Exercise units, paired seam senses and invalid closed-turn inputs."""
    def change(text, old, new):
        if text.count(old) != 1:
            raise ValueError(("review fixture", old))
        return text.replace(old, new)

    degrees = change(data, "#6=(NAMED_UNIT(*)PLANE_ANGLE_UNIT()SI_UNIT($,.RADIAN.));",
                     "#6=(CONVERSION_BASED_UNIT('DEGREE',#351) NAMED_UNIT(*) PLANE_ANGLE_UNIT());\n"
                     "#351=PLANE_ANGLE_MEASURE_WITH_UNIT(PLANE_ANGLE_MEASURE(0.017453292519943295),#352);\n"
                     "#352=(NAMED_UNIT(*) PLANE_ANGLE_UNIT() SI_UNIT($,.RADIAN.));")
    for angle in ("0.06981317007995423", "0.06981317008184651"):
        degrees = change(degrees, angle, str(math.degrees(float(angle))))
    tested = {"degrees": degrees}
    for j in (1, 2, 3):
        order = ["#271", "#272", "#273", "#294"]
        tested[f"loop_start_{j}"] = change(data, ",".join(order), ",".join(order[j:] + order[:j]))
    for text in tested.values():
        source.write_text(text)
        compare(reference, candidate, source, dest)

    invalid = {
        "zero_taper": ("0.06981317007995423", "0."),
        "excess_taper": ("0.06981317007995423", "1.8"),
        "wrong_taper": ("0.06981317007995423", "0.08"),
        "negative_radius": ("#265,1.3499999999999996", "#265,-1.35"),
        "lost_seam": ("#271,#272,#273,#294", "#271,#272,#294"),
        "duplicated_seam": ("#271,#272,#273,#294", "#271,#272,#271,#294"),
        "wrong_direction": ("#270,.F.", "#270,.T."),
        "wrong_rim": ("#257,.F.", "#257,.T."),
        "wrong_cap": ("#260),#234,.F.", "#260),#234,.T."),
        "reversed_wall": ("#296),#266,.F.", "#296),#266,.T."),
        "missing_floor": ("#230,#261,#297", "#230,#297"),
        "incorrect_diameter": ("#275,1.6996340597184614", "#275,1.9"),
        "open_spline": ("#241,#242,#243,#235", "#241,#242,#243,#237"),
        "dangling_spline": ("#256=SURFACE_CURVE('',#244", "#256=SURFACE_CURVE('',#65530"),
        "invalid_angle_unit": ("#6=(NAMED_UNIT(*)PLANE_ANGLE_UNIT()SI_UNIT($,.RADIAN.))",
                               "#6=(NAMED_UNIT(*) PLANE_ANGLE_UNIT() SI_UNIT($,.METRE.))"),
    }
    for name, pair in invalid.items():
        source.write_text(change(data, *pair))
        result = run(candidate, "--inspect-step", source).strip()
        if result not in ("invalid 0 0", "unsupported 0 0"):
            raise ValueError((name, result))
    return dict(accepted=list(tested), rejected=list(invalid))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("solidcore", type=Path)
    parser.add_argument("reference", type=Path)
    parser.add_argument("candidate", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--random-rotations", type=int, default=0)
    parser.add_argument("--iterations", type=int, default=0)
    args = parser.parse_args()
    if args.random_rotations < 0 or args.iterations < 0:
        parser.error("Counts must be nonnegative")
    fixture = args.solidcore / "crates/solidcore-step/tests/fixtures" / TAPER
    text = fixture.read_text()
    with tempfile.TemporaryDirectory() as name:
        source, dest = Path(name) / "source.step", Path(name) / "roundtrip.step"
        original, grids = compare(args.reference, args.candidate, fixture, dest, True)
        cases = variants(args.reference, args.candidate, text, source, dest)
        maxima = {}
        for index, matrix in enumerate(rotations(args.random_rotations)):
            source.write_text(rotated(text, matrix))
            try:
                row, _ = compare(args.reference, args.candidate, source, dest)
            except Exception as error:
                raise ValueError(("rotation", index, matrix)) from error
            for key, value in row.items():
                maxima[key] = max(maxima.get(key, 0.), value)
    result = dict(original=original, meshes=grids, variants=cases, rotations=index+1,
                  seed=SEED, max_errors=maxima)
    if args.iterations:
        result["timing"] = timing(args.reference, args.candidate, fixture, args.iterations)
    args.output.write_text(json.dumps(result, indent=2, allow_nan=False) + "\n", encoding="utf8")
    print("Checked stepped bore", index+1, "rotations", maxima)


if __name__ == "__main__":
    main()
