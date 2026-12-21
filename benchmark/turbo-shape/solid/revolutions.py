"""Check rational surfaces of revolution against SolidCore and independent mass integrals."""

import argparse
import json
import math
import random
import subprocess
from pathlib import Path
import tempfile

from patches import check, rotations, run, timing
from tapers import rotated


S = math.sqrt(.5)
PROFILES = {
    "cylinder": (20., 20., 20., 15., 15., 1.),
    "cone": (20., 15., 10., 15., 15., 1.),
    "sphere": (20*S, 40*S, 20*S, 20., 20*S, S),
    "torus": (20+10*S, 20+20*S, 20+10*S, 10., 10*S, S),
    "placed_revolution": (20., 24., 20., 15., 15., 1.),
}


def group(values):
    return "(" + ",".join(map(str, values)) + ")"


def generate(profile, transpose=False):
    """Build two independently trimmed half turns and two planar caps in millimetres."""
    low, middle, high, z, h, weight = profile
    rows = []

    def add(entity):
        ref = f"#{len(rows) + 1}"
        rows.append(f"{ref}={entity};")
        return ref

    def point(x, y, z):
        return add(f"CARTESIAN_POINT('',{group((x, y, z))})")

    def axis(x, y, z):
        return add(f"DIRECTION('',{group((x, y, z))})")

    def frame(center, normal, x):
        return add(f"AXIS2_PLACEMENT_3D('',{center},{normal},{x})")

    def edge(a, b, curve):
        return add(f"EDGE_CURVE('',{a},{b},{curve},.T.)")

    def face(surface, edges, flags, same=True):
        oriented = [add(f"ORIENTED_EDGE('',*,*,{e},.{flag}.)") for e, flag in zip(edges, flags, strict=True)]
        loop = add(f"EDGE_LOOP('',{group(oriented)})")
        bound = add(f"FACE_OUTER_BOUND('',{loop},.T.)")
        return add(f"ADVANCED_FACE('',({bound}),{surface},.{'T' if same else 'F'}.)")

    up, right = axis(0., 0., 1.), axis(1., 0., 0.)
    caps, rims, vertices = [], [], []
    for radius, level in ((low, z-h), (high, z+h)):
        f = frame(point(0., 0., level), up, right)
        circle = add(f"CIRCLE('',{f},{radius})")
        a, b = [add(f"VERTEX_POINT('',{point(sign*radius, 0., level)})") for sign in (1, -1)]
        vertices.append((a, b))
        rims.append((edge(a, b, circle), edge(b, a, circle)))
        caps.append(add(f"PLANE('',{f})"))

    rails, patches = [], []
    for i, sign in enumerate((1, -1)):
        samples = [(low, z-h, 1.), (middle, z, weight), (high, z+h, 1.)]
        xy = [(1., 0., 1.), (1., 1., S), (0., 1., 1.), (-1., 1., S), (-1., 0., 1.)]
        net = [[point(sign*x*r, sign*y*r, t) for r, t, _ in samples] for x, y, _ in xy]
        weights = [[a*b for _, _, b in samples] for _, _, a in xy]
        if weight == S:
            f = frame(point(sign*(low-h), 0., z), axis(0., -float(sign), 0.),
                      axis(float(sign), 0., 0.))
            rail = add(f"CIRCLE('',{f},{h/S})")
        else:
            rail = add(f"B_SPLINE_CURVE_WITH_KNOTS('',2,{group(net[0])},.UNSPECIFIED.,"
                       ".F.,.F.,(3,3),(0.,1.),.UNSPECIFIED.)")
        rails.append(edge(vertices[0][i], vertices[1][i], rail))
        mult, knots = ["(3,2,3)", "(3,3)"], ["(0.,0.5,1.)", "(0.,1.)"]
        if transpose:
            net, weights = zip(*net), zip(*weights)
            mult.reverse()
            knots.reverse()
        patches.append(add(
            f"(BOUNDED_SURFACE()B_SPLINE_SURFACE(2,2,{group(map(group, net))},"
            f".UNSPECIFIED.,.F.,.F.,.F.)B_SPLINE_SURFACE_WITH_KNOTS({','.join(mult+knots)},"
            f".UNSPECIFIED.)GEOMETRIC_REPRESENTATION_ITEM()RATIONAL_B_SPLINE_SURFACE("
            f"{group(map(group, weights))})REPRESENTATION_ITEM('')SURFACE())"))

    faces = [face(patches[i], [rims[0][i], rails[1-i], rims[1][i], rails[i]], "TTFF", not transpose)
             for i in range(2)]
    faces.extend([face(caps[0], rims[0], "FF", False), face(caps[1], rims[1], "TT")])
    shell = add(f"CLOSED_SHELL('',{group(faces)})")
    add(f"MANIFOLD_SOLID_BREP('',{shell})")
    return "\n".join(["ISO-10303-21;", "HEADER;", "FILE_DESCRIPTION(('rotation'),'2;1');",
                      "FILE_NAME('turn.step','',(''),(''),'','','');",
                      "FILE_SCHEMA(('AUTOMOTIVE_DESIGN'));", "ENDSEC;", "DATA;",
                      *rows, "ENDSEC;", "END-ISO-10303-21;", ""])


def integrate(profile):
    """Integrate circular slices independently of either B-rep and both UV parameterizations."""
    low, mid, high, _, h, weight = profile

    def sample(i):
        t = i / 4096
        if weight == 1.:
            r = (1-t)**2*low + 2*t*(1-t)*mid + t*t*high
            dr = 2*((1-t)*(mid-low) + t*(high-mid))
            dz = 2*h
        else:
            a = (t-.5)*math.pi/2
            r = low-h + h/S*math.cos(a)
            dr = -h/S*math.sin(a)*math.pi/2
            dz = h/S*math.cos(a)*math.pi/2
        k = (1 if i in (0, 4096) else 4 if i % 2 else 2)*math.pi/12288
        return 2*k*r*math.hypot(dr, dz), k*r*r*dz

    areas, volumes = zip(*(sample(i) for i in range(4097)))
    return math.fsum(areas)+math.pi*(low*low+high*high), math.fsum(volumes)


def fillets(args, path):
    """Retain unmodified tensor entities from the original fitted part, without its trims."""
    source = (args.solidcore / "crates/solidcore-step/tests/fixtures" /
              "discord-2026-10-30-fillet.step")
    lines = source.read_text().splitlines()
    path.write_text("\n".join([*lines[:lines.index("DATA;")+1],
                              *(s for s in lines if "=CARTESIAN_POINT" in s or
                                "=(BOUNDED_SURFACE" in s), "ENDSEC;", "END-ISO-10303-21;"]))
    record = json.loads(run(args.reference, "--fitted-record", source))["record"]
    turns = [f["surface"] for f in record["faces"] if f["surface"]["kind"] == "placed_revolution"]
    results = run(args.candidate, "--revolutions", path).splitlines()
    if len(turns) != 4 or len(results) != 4:
        raise ValueError("missing fillets")
    gaps = []
    for turn, line in zip(turns, results):
        name, swap, _, _, error, *data = line.split()
        if name != "placed_revolution" or swap != "1":
            raise ValueError(line)
        origin, axis, profile = data[:3], data[3:6], data[6:]
        origin = list(map(float, origin))
        check(math.dist(list(map(float, axis)), turn["axis"]), 1e-10, "axis")
        gap = [p-q for p, q in zip(origin, turn["origin"])]
        dz = sum(a*b for a, b in zip(gap, turn["axis"]))
        check(math.dist(gap, [dz*b for b in turn["axis"]]), 1e-9, "axis line")
        expected = []
        for x, y, z, w in turn["profile"]["homogeneous"]:
            p = [v/w-o for v, o in zip((x, y, z), origin)]
            height = sum(a*b for a, b in zip(p, turn["axis"]))
            expected.extend([math.dist(p, [height*b for b in turn["axis"]]), height, w])
        check(math.dist(list(map(float, profile)), expected), 1e-9, "meridian")
        gaps.append(float(error))
    return gaps


def rings(args):
    """Compare every point in order, including zero counts, negative radii and invalid axes."""
    rng = random.Random(12071)
    directions = [(0., 0., 0.), (0., 1., 0.), (0., -1., 0.), (0., 0., 2.), (0., 1., 1e-13),
                  (0., 0., 1e-15), (0., 1., 1e-11)]
    samples = []
    for i in range(2048):
        start = [rng.uniform(-100., 100.) for _ in range(3)]
        axis = directions[i] if i < len(directions) else [rng.uniform(-5., 5.) for _ in range(3)]
        samples.append([*start, *axis, rng.uniform(-20., 20.), rng.uniform(-50., 50.), (i+3) % 65])
    payload = "".join(" ".join(map(str, values))+"\n" for values in samples)

    def evaluate(program):
        text = subprocess.check_output([program, "--rings"], input=payload, text=True)
        return list(map(json.loads, text.splitlines()))

    worst, count, invalid = 0., 0, 0
    for inputs, a, b in zip(samples, evaluate(args.reference), evaluate(args.candidate), strict=True):
        if a is None or b is None:
            if a != b or math.hypot(*inputs[3:6]) >= 1e-12:
                raise ValueError(("invalid ring", inputs, a, b))
            invalid += 1
            continue
        if len(a) != inputs[-1]:
            raise ValueError("ring size")
        for p, q in zip(a, b, strict=True):
            gap = math.dist(p, q)
            check(gap, 1e-10, "station")
            worst = max(worst, gap)
            count += 1
    return dict(cases=len(samples), points=count, invalid=invalid, worst_mm=worst)


def axis(args, path, name):
    """Compare directed axes, allowing a shift along the line."""
    a, b = (json.loads(run(p, "--rotation-axis", path)) for p in (args.reference, args.candidate))
    if name in ("sphere", "placed_revolution"):
        if a is not None or b is not None:
            raise ValueError((name, a, b))
        return
    (p, u), (q, v) = a, b
    check(math.dist(u, v), 1e-12, "directed unit axis")
    delta = [x-y for x, y in zip(p, q)]
    level = sum(x*y for x, y in zip(delta, u))
    check(math.dist(delta, [level*x for x in u]), 1e-9, "common line")


def malformed(args, path):
    """Break one invariant at a time and require atomic rejection of the complete solid."""
    data = generate(PROFILES["cylinder"])
    changes = {
        "fold": ("#30=CARTESIAN_POINT('',(0.0,20.0,15.0))",
                 "#30=CARTESIAN_POINT('',(0.0,-60.0,15.0))"),
        "wrong_side": ("(#64),#40,.T.", "(#64),#40,.F."),
        "duplicate_use": ("(#59,#60,#61,#62)", "(#59,#60,#61,#60)"),
        "missing_wall": ("(#65,#72,#77,#82)", "(#65,#77,#82)"),
        "pinch": ("#30=CARTESIAN_POINT('',(0.0,20.0,15.0))",
                  "#30=CARTESIAN_POINT('',(0.0,-20.0,15.0))"),
        "off_circle": ("CIRCLE('',#4,20.0)", "CIRCLE('',#4,20.01)"),
    }
    for name, (before, after) in changes.items():
        if data.count(before) != 1:
            raise ValueError(("review fixture", name))
        path.write_text(data.replace(before, after))
        result = run(args.candidate, "--inspect-step", path).strip()
        if result not in ("invalid 0 0", "unsupported 0 0"):
            raise ValueError((name, result))
    return list(changes)


def validate(args, path, copy, name, transpose):
    """Check original, native export, material properties, all face areas and welded displays."""
    axis(args, path, name)
    expected = integrate(PROFILES[name])
    record = json.loads(run(args.reference, "--patch-record", path))
    for key in ("record", "prepared"):
        body = record[key]
        kind = "rational_spline" if key == "prepared" and name == "placed_revolution" else name
        if ([len(body[k]) for k in ("vertices", "edges", "faces")] != [4, 6, 4] or
                [f["surface"]["kind"] for f in body["faces"]] != [kind, kind, "plane", "plane"]):
            raise ValueError((name, key))
    turns = run(args.candidate, "--revolutions", path).splitlines()
    if len(turns) != 2:
        raise ValueError("missing rotation")
    for result in turns:
        check(float(result.split()[3])-math.pi, 1e-10, "half-turn")
        if result.split()[:3] != [name, str(int(not transpose)), str(int(transpose))]:
            raise ValueError(result)
    lines = [line.split() for line in run(args.candidate, "--patch-record", path).splitlines()]
    for label, values in (("mass", [record["area"], record["volume"], *record["centroid"]]),
                          ("inertia", sum(record["inertia"], [])), ("areas", record["face_areas"])):
        row, = [v for key, *v in lines if key == label]
        if label == "mass":
            check(float(row.pop()), 1e-9, "edge gap")
        for a, b in zip(map(float, row), values, strict=True):
            check(a-b, 1e-6 if label == "inertia" else 1e-8, label)
    meshes = [int(line[2]) for line in lines if line[0] == "mesh"]
    if len(meshes) != 3:
        raise ValueError("missing mesh")
    picks = [v for k, *v in lines if k == "cylinder"]
    if len(picks) != (2 if name == "cylinder" else 0):
        raise ValueError(("cylinder count", picks))
    for pick in picks:
        check(math.dist(list(map(float, pick[-5:])), [20, 0, 30, 0, int(transpose)]), 1e-10,
              "cylinder dimensions and orientation")
    status, actual = run(args.candidate, "--inspect-step", path, copy).splitlines()
    if status != "ok 1 0":
        raise ValueError(status)
    original = run(args.reference, "--measure-step", path).split()
    if original[:4] != ["body", "4", "6", "4"]:
        raise ValueError(original)
    for row in (actual.split(), run(args.reference, "--measure-step", copy).split(),
                run(args.candidate, "--inspect-step", copy, path).splitlines()[1].split()):
        if row[:4] != original[:4]:
            raise ValueError(row)
        for a, b in zip(map(float, row[4:]), map(float, original[4:]), strict=True):
            check(a-b, 1e-8, "exchange")
    errors = [abs(float(v)-e) for e, v in zip(expected, actual.split()[4:6])]
    check(max(errors), 1e-8, "independent mass")
    return dict(mesh_triangles=meshes, area_error=errors[0], volume_error=errors[1])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("solidcore", type=Path)
    parser.add_argument("reference", type=Path)
    parser.add_argument("candidate", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--iterations", type=int, default=0)
    parser.add_argument("--random", type=int, default=0)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as tmp:
        path, copy = (Path(tmp)/p for p in ("source.step", "copy.step"))
        report = dict(rings=rings(args), fillet_gaps=fillets(args, path), cases={}, rotations=0,
                      rejected=malformed(args, path))
        for name, profile in PROFILES.items():
            for transpose in (False, True):
                text = generate(profile, transpose)
                path.write_text(text)
                case = validate(args, path, copy, name, transpose)
                report["cases"][name+("-v" if transpose else "-u")] = case
                area, volume = integrate(profile)
                for matrix in rotations(args.random):
                    path.write_text(rotated(text, matrix))
                    turns = run(args.candidate, "--revolutions", path).splitlines()
                    if len(turns) != 2 or any(line.split()[0] != name for line in turns):
                        raise ValueError((name, matrix, turns))
                    status, row = run(args.candidate, "--inspect-step", path, copy).splitlines()
                    if status != "ok 1 0" or row.split()[:4] != ["body", "4", "6", "4"]:
                        raise ValueError((matrix, row))
                    for v, target in zip(row.split()[4:6], (area, volume)):
                        check(float(v)-target, 1e-8, "rotated mass")
                    if run(args.candidate, "--inspect-step", copy).strip() != "ok 1 0":
                        raise ValueError(("rotated export", matrix, name))
                    report["rotations"] += 1
                if args.iterations and not transpose:
                    path.write_text(text)
                    case["timing"] = timing(args.reference, args.candidate, path, args.iterations)
                print(name, transpose, case, flush=True)
        args.output.write_text(json.dumps(report, indent=2)+"\n")


if __name__ == "__main__":
    main()
