"""Check exact STEP parts and world placements independently against SolidCore."""

import argparse
import json
import math
from pathlib import Path
import re
import tempfile

from patches import rotations, run, timing


def replace(text, before, after):
    """Do not let upstream fixture changes silently remove a test."""
    if text.count(before) != 1:
        raise ValueError(before)
    return text.replace(before, after)


def read(program, source, count=4):
    """Keep local properties and placed instances distinct, including duplicate uses."""
    bodies, placed, mass = [], [], None
    for row in run(program, "--placed-step", source).splitlines():
        kind, *raw = row.split()
        values = list(map(float, raw))
        if not all(map(math.isfinite, values)):
            raise ValueError(row)
        if kind == "body" and len(values) == 14 and values[0] == len(bodies):
            bodies.append(values[1:])
        elif kind == "placed" and len(values) == 17 and 0 <= int(values[0]) < len(bodies):
            placed.append((int(values[0]), values[1:]))
        elif kind == "mass" and len(values) == 14 and mass is None:
            mass = values
        else:
            raise ValueError(row)
    if len(bodies) != 2 or len(placed) != count:
        raise ValueError((source, len(bodies), len(placed)))
    return bodies, placed, mass


def multiply(a, b):
    """Multiply two small matrices in conventional row order."""
    return [[math.fsum(x * y for x, y in zip(row, column)) for column in zip(*b)] for row in a]


def combine(bodies, placed):
    """Two-pass summation using independent Rust body integrals at one g/cm³."""
    parts = []
    for index, matrix in placed:
        volume, x, y, z, *tensor = bodies[index]
        a, b, c = (matrix[i:12:4] for i in range(3))
        det = (a[0] * (b[1] * c[2] - b[2] * c[1]) - a[1] * (b[0] * c[2] - b[2] * c[0])
               + a[2] * (b[0] * c[1] - b[1] * c[0]))
        weight = abs(det) * 1e-6
        center = [math.fsum(p * q for p, q in zip(matrix[i::4], (x, y, z, 1.))) for i in range(3)]
        trace = sum(tensor[::4]) / 2
        covariance = [[trace * (i == j) - tensor[3*i+j] for j in range(3)] for i in range(3)]
        world = multiply(multiply([a, b, c], covariance), list(zip(a, b, c)))
        parts.append((volume * weight, center, world, weight))
    mass = math.fsum(p[0] for p in parts)
    center = [math.fsum(p[0] * p[1][i] for p in parts) / mass for i in range(3)]
    tensor = [0.] * 9
    for m, origin, moment, weight in parts:
        d = [a - b for a, b in zip(origin, center)]
        for i in range(3):
            for j in range(3):
                if i == j:
                    tensor[i*3+j] += sum(weight * moment[k][k] + m * d[k]**2
                                         for k in range(3) if k != i)
                else:
                    tensor[i*3+j] -= weight * moment[i][j] + m * d[i] * d[j]
    return [mass * 1e6, mass, *center, *tensor]


def compare(reference, candidate, source, saved, maxima, original=False):
    """Rebuild on both sides before and after export and require every placement to survive."""
    rows = run(candidate, "--inspect-step", source, saved).splitlines()
    if rows[0] != "ok 2 0" or len(rows) != 3:
        raise ValueError((source, rows))
    text = saved.read_text()
    if text.count("MANIFOLD_SOLID_BREP(") != 2:
        raise ValueError("instances were baked into separate parts")
    ref_bodies, ref_placed, _ = read(reference, source)
    expected = combine(ref_bodies, ref_placed)

    def bound(key, first, second, absolute, relative=0.):
        if not math.isclose(first, second, abs_tol=absolute, rel_tol=relative):
            raise ValueError((source, key, first, second))
        maxima[key] = max(maxima.get(key, 0.), abs(first-second))

    if original:
        # Actual locations from the upstream step_assembly_real test.
        for i, (part, transform) in enumerate(ref_placed):
            turns = [0., 1., 0., 0., -1., 0., 0., 0.] if i < 2 else [1., 0., 0., 0., 0., 1., 0., 0.]
            xy = [52.125184115, -662.908156057] if i < 2 else [0., 0.]
            world = [*turns, 0., 0., 1., 0., *xy, 167.14 if i % 2 == 0 else 0., 1.]
            if i % 2 != part or max(abs(a-b) for a, b in zip(world, transform)) > 1e-10:
                raise ValueError("Unexpected original placement")
        if text.count("NEXT_ASSEMBLY_USAGE_OCCURRENCE(") != 10 or text.count("=PRODUCT(") != 9:
            raise ValueError("Lost part or occurrence")
    for program, file in ((candidate, source), (candidate, saved), (reference, saved)):
        bodies, placed, mass = read(program, file)
        for left, right in zip(ref_bodies, bodies):
            bound("local_volume_mm3", left[0], right[0], 1e-8)
            for i in range(1, 4):
                bound("local_center_mm", left[i], right[i], 1e-8)
            for i in range(4, 13):
                bound("local_inertia_mm5", left[i], right[i], 1e-5, 1e-12)
        for (index, a), (other, b) in zip(ref_placed, placed):
            if index != other:
                raise ValueError("Part association or instance order changed")
            for i in range(16):
                bound("translation_mm" if 12 <= i < 15 else "axis", a[i], b[i],
                      1e-8 if 12 <= i < 15 else 1e-11)
        if program == candidate:
            if not mass:
                raise ValueError("Missing assembly properties")
            for i, x in enumerate(expected):
                key = ("volume_mm3" if i == 0 else "mass_kg" if i == 1 else
                       "center_mm" if i < 5 else "inertia_kg_mm2")
                bound(key, x, mass[i], 1e-12 if i == 1 else 1e-8, 2e-12)
    return expected


def variants(text):
    """Exercise representation ownership, units, map origins and affine targets."""
    yield "standard_items", replace(text, "#109952,#15);", "#15,#109952);")
    yield "reverse_representations", replace(text, "#109939,#16)", "#16,#109939)")
    yield "linked_shape", replace(text, "#109995,#109967)", "#109996,#109967)")
    yield "shared_identity", replace(text, "(#15,#109952,#110898)", "(#15,#110898)")
    yield "cycle_seam_order", replace(text, "#110068,#110069,#110070,#110071,#110072",
                                      "#110072,#110068,#110069,#110070,#110071")
    yield "seam_first", replace(text, "#110040,#110057,#110075", "#110075,#110057,#110040")
    yield "parent_metres", replace(replace(text, "#8=(LENGTH_UNIT()NAMED_UNIT(*)SI_UNIT(.MILLI.",
                                          "#8=(LENGTH_UNIT()NAMED_UNIT(*)SI_UNIT($"),
                                   "(52.125184115,-662.908156057,0.)",
                                   "(0.052125184115,-0.662908156057,0.)")
    mapped = replace(text, "'washer body',(#15),#109993", "'washer body',(#15,#200005),#109993")
    target = """#200001=CARTESIAN_POINT('',(2.,-3.,7.));
#200002=AXIS2_PLACEMENT_3D('',#200001,#13,#14);
#200003=REPRESENTATION_MAP(#200002,#109996);
#200004=CARTESIAN_POINT('',(-2.,1.,12.));
#200005=MAPPED_ITEM('mapped',#200003,#200006);
#200006="""
    linked = "#110085=SHAPE_REPRESENTATION_RELATIONSHIP('','',#109995,#109996);"
    for key, operator in (
        ("mapped_frame", "AXIS2_PLACEMENT_3D('',#200004,#13,#109951)"),
        ("mapped_uniform", "CARTESIAN_TRANSFORMATION_OPERATOR_3D('',$,$,#200004,2.,$)"),
        ("mapped_reflection", "CARTESIAN_TRANSFORMATION_OPERATOR_3D_NON_UNIFORM('','',$,$,#200004,1.,$,-2.,3.)"),
        ("mapped_shear", "CARTESIAN_TRANSFORMATION_OPERATOR_3D_NON_UNIFORM('','','',#200007,$,#200004,2.,$,3.,4.)")):
        changed = replace(mapped, linked, target + operator + ";")
        if key == "mapped_shear":
            changed = replace(changed, "#200001=", "#200007=DIRECTION('',(1.,.5,0.));\n#200001=")
        yield key, changed


def damaged(text):
    """Break the graph, a placement or a circular edge without touching unrelated geometry."""
    for name, before, after in (
        ("dangling_child", "#25,#109948,$", "#25,#555555,$"),
        ("dangling_placement", "#109952,#15);", "#999999,#15);"),
        ("cycle", "#25,#109948,$", "#109948,#109948,$"),
        ("missing_shape", "#23,#16);", "#23,#999999);"),
        ("missing_product", "#130661,#328);", "#999999,#328);"),
        ("missing_cdsr", "#109954,#109956);", "#109954,#23);"),
        ("wrong_context", "#109939,#16)", "#109939,#109967)"),
        ("missing_rep", "#109939,#16)", "#999999,#16)"),
        ("bad_axes", "#109949,#109950,#109951", "#109949,#109950,#109950"),
        ("off_rim", "748.374534462,55.466378405", "749.374534462,55.466378405"),
        ("open_seam", "#110068,#110069,#110070,#110071,#110072", "#110068,#110069,#110070,#110072"),
        ("repeated_arc", "#110068,#110069,#110070,#110071,#110072", "#110068,#110069,#110069,#110071,#110072"),
        ("wrong_sense", "#110021,#110023,#110028,.T.", "#110021,#110023,#110028,.F."),
    ):
        yield name, replace(text, before, after)
    yield "orphan_transform", replace(text, "ENDSEC;\nEND-ISO-10303-21;",
                                      "#200003=ITEM_DEFINED_TRANSFORMATION('','',#109952,#15);\nENDSEC;\nEND-ISO-10303-21;")


def rotate_frame(text, number, basis):
    """Set axes of one product occurrence without rotating definition-space geometry."""
    for node, vector in zip((number, number+1), (basis[2], basis[0])):
        axes = ",".join(format(v, ".17g") for v in vector)
        text, count = re.subn(rf"#{node}=DIRECTION\('',\([^)]*\)\);",
                              f"#{node}=DIRECTION('',({axes}));", text)
        if count != 1:
            raise ValueError(node)
    return text


def repeated(text, levels):
    """Wrap the real root in shared binary subassemblies with independent XYZ offsets."""
    parents = []
    definition, shape = 25, 16
    for level in range(levels):
        key = 300000 + 40 * level
        frame = [0, 0, 0]
        frame[level % 3] = 2000 << (level // 3)
        xyz = ",".join(f"{v}." for v in frame)
        parents += [
            f"#{key}=PRODUCT('level-{level}','level-{level}','',(#327));",
            f"#{key+1}=PRODUCT_DEFINITION_FORMATION('','',#{key});",
            f"#{key+2}=PRODUCT_DEFINITION('design','',#{key+1},#328);",
            f"#{key+3}=PRODUCT_DEFINITION_SHAPE('','',#{key+2});",
            f"#{key+4}=CARTESIAN_POINT('',({xyz}));",
            f"#{key+5}=AXIS2_PLACEMENT_3D('',#{key+4},#13,#14);",
            f"#{key+6}=SHAPE_REPRESENTATION('',(#15,#{key+5}),#10);",
            f"#{key+7}=SHAPE_DEFINITION_REPRESENTATION(#{key+3},#{key+6});",
        ]
        for offset, target in enumerate((15, key + 5)):
            base = key + 10 + offset * 5
            parents += [
                f"#{base}=NEXT_ASSEMBLY_USAGE_OCCURRENCE('child-{offset}','','',#{key+2},#{definition},$);",
                f"#{base+1}=PRODUCT_DEFINITION_SHAPE('','',#{base});",
                f"#{base+2}=ITEM_DEFINED_TRANSFORMATION('','',#15,#{target});",
                f"#{base+3}=(REPRESENTATION_RELATIONSHIP('','',#{shape},#{key+6})"
                f"REPRESENTATION_RELATIONSHIP_WITH_TRANSFORMATION(#{base+2})"
                "SHAPE_REPRESENTATION_RELATIONSHIP());",
                f"#{base+4}=CONTEXT_DEPENDENT_SHAPE_REPRESENTATION(#{base+3},#{base+1});",
            ]
        definition, shape = key + 2, key + 6
    end = "ENDSEC;\nEND-ISO-10303-21;"
    return replace(text, end, "\n".join(parents) + "\n" + end)


def stress(reference, candidate, source, saved, raw):
    """Validate a compact graph with 98,303 visits and 32,768 distinct body placements."""
    source.write_text(repeated(raw, 13), encoding="utf8")
    run(candidate, "--inspect-step", source, saved)
    if saved.read_text().count("MANIFOLD_SOLID_BREP(") != 2:
        raise ValueError("Duplicated prototype geometry")
    size = 4 << 13
    bodies, placed, _ = read(reference, source, size)
    total = combine(bodies, placed)
    distinct = {(i, *p[12:15]) for i, p in placed}
    if len(distinct) != size:
        raise ValueError("Lost repeated placement")
    errors = [0.] * len(total)
    matrix_error = 0.
    for program, path in ((candidate, source), (candidate, saved), (reference, saved)):
        _, instances, measured = read(program, path, size)
        for (a, p), (b, q) in zip(placed, instances):
            if a != b:
                raise ValueError("Changed child order")
            matrix_error = max(matrix_error, max(abs(x-y) for x, y in zip(p, q)))
        if program == candidate:
            for i, (x, y) in enumerate(zip(total, measured)):
                errors[i] = max(errors[i], abs(x-y))
    if matrix_error > 1e-9 or any(errors[i] > limit for i, limit in
                                  enumerate((1e-3, 1e-9, 1e-8, 1e-8, 1e-8))):
        raise ValueError((matrix_error, errors))
    inertia_error = max(errors[5:]) / max(map(abs, total[5:]))
    if inertia_error > 1e-11:
        raise ValueError((inertia_error, errors))
    source.write_text(repeated(raw, 14), encoding="utf8")
    if run(candidate, "--inspect-step", source).strip() != "invalid 0 0":
        raise ValueError("Excessive expansion")
    return dict(instances=size, visits=98303, rejected_visits=196607,
                bytes=saved.stat().st_size, matrix_error=matrix_error,
                volume_mm3=errors[0], mass_kg=errors[1], center_mm=max(errors[2:5]),
                inertia_max_abs_kg_mm2=max(errors[5:]), inertia_normalized=inertia_error)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("solidcore", type=Path)
    parser.add_argument("reference", type=Path)
    parser.add_argument("candidate", type=Path)
    parser.add_argument("report", type=Path)
    parser.add_argument("--random", type=int, default=0)
    parser.add_argument("--sweep", action="store_true")
    parser.add_argument("--large", action="store_true")
    parser.add_argument("--iterations", type=int, default=0)
    args = parser.parse_args()
    source = args.solidcore / "crates/solidcore-ops/tests/data/assembly_extract.stp"
    raw = source.read_text(encoding="utf8")
    result = dict(parts=9, uses=10, shapes=2, instances=4, variants=[], rejected=[], maxima={})
    with tempfile.TemporaryDirectory() as tmp:
        path, saved = Path(tmp) / "variant.step", Path(tmp) / "saved.step"

        def trial(name, text):
            path.write_text(text, encoding="utf8")
            try:
                return compare(args.reference, args.candidate, path, saved, result["maxima"],
                               original=name == "original")
            except Exception:
                print("Failed", name)
                raise

        result["original"] = trial("original", raw)
        for key, text in variants(raw):
            trial(key, text)
            result["variants"].append(key)
        for key, text in damaged(raw):
            path.write_text(text, encoding="utf8")
            status = run(args.candidate, "--inspect-step", path).strip()
            if status not in ("invalid 0 0", "unsupported 0 0"):
                raise ValueError((key, status))
            result["rejected"].append(key)
        frames = list(rotations(args.random))
        for i, basis in enumerate(frames):
            text = rotate_frame(raw, 109950, basis)
            text = rotate_frame(text, 109978, frames[(i+13) % len(frames)])
            trial(i, text)
        result["frames"] = len(frames)
        if args.large:
            result["large"] = stress(args.reference, args.candidate, path, saved, raw)
        if args.sweep:
            # Keep the seam below the circle center. Vary the non-seam vertex
            # through both major/minor arrangements and the exact half-turn.
            for angle in range(1, 360):
                radians = math.radians(angle)
                x = 718.374534462 + 30 * math.sin(radians)
                y = 55.466378405 - 30 * math.cos(radians)
                text = replace(raw, "748.374534462,55.466378405,-1239.200285245",
                               f"{x:.14f},{y:.14f},-1239.200285245")
                trial(f"rim_{angle}", text)
                # Rotate both ends of the seam, then change the native zero
                # longitude of the wall and circle independently of the seam.
                dx, dy = math.sin(radians), -math.cos(radians)
                seam = raw.replace("718.374534462,25.466378405", f"{x:.14f},{y:.14f}")
                seam = replace(seam, "748.374534462,55.466378405",
                               f"{718.374534462-30*dy:.14f},{55.466378405+30*dx:.14f}")
                trial(f"seam_{angle}", seam)
                for item in (110060, 110050):
                    original = f"#{item}=DIRECTION('',(0.,-1.,-0.));"
                    direction = f"#{item}=DIRECTION('',({dx:.17f},{dy:.17f},0.));"
                    trial(f"frame_{item}_{angle}", replace(raw, original, direction))
            result["rim_angles"] = result["seam_angles"] = 359
            result["circle_axes"] = result["wall_axes"] = 359
    if args.iterations:
        result["timing"] = timing(args.reference, args.candidate, source, args.iterations, assembly=True)
    args.report.write_text(json.dumps(result, indent=2) + "\n", encoding="utf8")
    print(result)


if __name__ == "__main__":
    main()
