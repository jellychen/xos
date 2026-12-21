"""Compare periodic cylindrical step walls with exact area and volume integrals."""

import argparse
import json
import math
import random
import re
from pathlib import Path
import tempfile

from patches import check, rotations, run, timing
from tapers import rotated
from walls import sample


def generate(radius, low, high, angle, split=False, sense=True, count=1):
    """Cut a circular segment down to the lower deck and retain the doubled source seam."""
    rows = []
    x, y = radius*math.cos(angle), radius*math.sin(angle)

    def add(text):
        rows.append(f"#{len(rows)+1}={text};")
        return f"#{len(rows)}"

    def coordinates(p, kind="CARTESIAN_POINT"):
        values = ",".join(str(float(t)).upper() for t in p)
        return add(f"{kind}('',({values}))")

    def frame(p, n=(0, 0, 1), u=(1, 0, 0)):
        return add(f"AXIS2_PLACEMENT_3D('',{coordinates(p)},{coordinates(n,'DIRECTION')},"
                   f"{coordinates(u,'DIRECTION')})")

    def circle(z):
        return add(f"CIRCLE('',{frame((0, 0, z))},{radius})")

    def vertex(p):
        return p, add(f"VERTEX_POINT('',{coordinates(p)})")

    def edge(a, b, curve=None):
        if curve is None:
            delta = [t-s for s, t in zip(a[0], b[0])]
            normal = coordinates([v/math.hypot(*delta) for v in delta], "DIRECTION")
            vector = add(f"VECTOR('',{normal},1.)")
            curve = add(f"LINE('',{coordinates(a[0])},{vector})")
        return add(f"EDGE_CURVE('',{a[1]},{b[1]},{curve},.T.)")

    def face(support, chain, positive=True):
        oriented = [add(f"ORIENTED_EDGE('',*,*,{item.lstrip('-')},"
                        f".{'F' if item.startswith('-') else 'T'}.)") for item in chain]
        loop = add(f"EDGE_LOOP('',({','.join(oriented)}))")
        bound = add(f"FACE_OUTER_BOUND('',{loop},.T.)")
        return add(f"ADVANCED_FACE('',({bound}),{support},.{'T' if positive else 'F'}.)")

    bottom, top = vertex((radius, 0, 0)), vertex((radius, 0, low))
    base, lower, upper = circle(0), circle(low), circle(high)
    closed, seam = edge(bottom, bottom, base), edge(bottom, top)
    corners = []
    for i in range(count):
        t = math.tau*i/count
        u, v = math.cos(t), math.sin(t)
        corners.append([vertex((x*u-sign*y*v, x*v+sign*y*u, z))
                        for z in (low, high) for sign in (1, -1)])
    ledges, risers, crown, outer = [], [], [], []
    for i, (a, b, c, d) in enumerate(corners):
        left, right = edge(a, c), edge(b, d)
        sill, head = edge(a, b), edge(d, c)
        if not i or (split and 2*i == count):
            middle = top if not i else vertex((-radius, 0, low))
            lips = [edge(b, middle, lower), edge(middle, a, lower)]
        else:
            lips = [edge(b, a, lower)]
        dest = corners[(i+1) % count][3]
        if split and 2*i+1 == count:
            middle = vertex((-radius, 0, high))
            cap = [edge(c, middle, upper), edge(middle, dest, upper)]
        else:
            cap = [edge(c, dest, upper)]
        ledges.append(face(add(f"PLANE('',{frame((0,0,low))})"), [*lips, sill]))
        t = math.tau*i/count
        u, v = math.cos(t), math.sin(t)
        plane = frame((x*u, x*v, low), (u, v, 0.), (-v, u, 0.))
        risers.append(face(add(f"PLANE('',{plane})"), [left, "-"+head, "-"+right, "-"+sill]))
        crown.extend([head, *cap])
        outer.extend(["-"+right, *lips, left, *cap])

    axis = (0, 0, 1 if sense else -1)
    wall = add(f"CYLINDRICAL_SURFACE('',{frame((0,0,0), axis)},{radius})")
    ordered = outer[2:] + outer[:2]
    chain = [closed, seam, *(e[1:] if e.startswith("-") else "-"+e for e in reversed(ordered)),
             "-"+seam]
    parts = [face(add(f"PLANE('',{frame((0,0,0))})"), ["-"+closed], False),
             face(wall, chain), face(add(f"PLANE('',{frame((0,0,high))})"), crown),
             *ledges, *risers]
    shell = add(f"CLOSED_SHELL('',({','.join(parts)}))")
    add(f"MANIFOLD_SOLID_BREP('stepped cylinder',{shell})")
    return "\n".join(["ISO-10303-21;", "HEADER;", "FILE_DESCRIPTION(('step wall'),'2;1');",
                      "FILE_NAME('profile.step','',(''),(''),'','','');",
                      "FILE_SCHEMA(('AUTOMOTIVE_DESIGN'));", "ENDSEC;", "DATA;",
                      *rows, "ENDSEC;", "END-ISO-10303-21;", ""])


def exact(radius, low, high, angle, count):
    """Integrate the circular segment removed from each horizontal slice."""
    disk = math.pi*radius**2
    half = radius*math.sin(angle)
    segment = radius**2*angle-half*radius*math.cos(angle)
    height = high-low
    wall = 2*radius*(math.pi*high-count*angle*height)
    riser = 2*half*height
    volume = disk*high-count*segment*height
    x = -2*height*half**3/(3*volume) if count == 1 else 0.
    z = .5*(disk*high**2-count*segment*(high**2-low**2))/volume
    areas = [disk, wall, disk-count*segment]+[segment]*count+[riser]*count
    return [math.fsum(areas), volume, x, 0., z], areas


def topology(record, n, split, exported):
    """Require two opposite traversals and count same-face pairs on the Rust side."""
    counts = [len(record[key]) for key in ("vertices", "edges", "faces")]
    target = ([4+4*n, 6+6*n, 4+2*n] if exported else
              [2+4*n+split, 3+6*n+split, 3+2*n])
    if counts != target or counts[0]-counts[1]+counts[2] != 2:
        raise ValueError((counts, target))
    uses = [[] for _ in record["edges"]]
    shell, = record["shells"]
    for ref in shell["faces"]:
        i = ref["face"]
        face = record["faces"][i]
        loop, = face["loops"]
        for use in loop["edges"]:
            uses[use["edge"]].append((i, use["forward"] == ref["forward"]))
    seams = 0
    for (first, a), (second, b) in uses:
        if a == b:
            raise ValueError("unpaired use")
        seams += first == second
    if seams != int(not exported):
        raise ValueError(("same-face edges", seams))


def compare(actual, expected, label, tolerance=1e-8):
    """Reject missing records as well as numerical deviations."""
    for a, b in zip(actual, expected, strict=True):
        check(a-b, tolerance, label)


def verify(args, source, copy, n, split, mass, areas):
    """Compare exact integrals, both Rust topology records and all six display meshes."""
    lines = [line.split() for line in run(args.candidate, "--patch-dense", source).splitlines()]

    def values(key):
        row, = [v for k, *v in lines if k == key]
        return list(map(float, row))

    measured = values("mass")
    compare(measured, [*mass, 0.], "mass and gap")
    halves = [areas[0], areas[1]/2, areas[1]/2, *areas[2:]]
    compare(values("areas"), halves, "individual area")
    if sum(row[0] == "cylinder" for row in lines) != 2:
        raise ValueError("missing cylinder supports")
    meshes = []
    for key, *row in lines:
        if key == "mesh":
            tolerance, triangles, bound, volume = map(float, row)
            check(bound, tolerance, "chord error")
            check(volume-mass[1], tolerance*mass[0], "packed volume")
            meshes.append(int(triangles))
    if len(meshes) != 6 or not min(meshes):
        raise ValueError("missing packed mesh")
    for path in (source, copy):
        data = json.loads(run(args.reference, "--patch-record", path))
        for key in ("record", "prepared"):
            topology(data[key], n, split, path == copy)
        compare([data["area"], data["volume"], *data["centroid"]], mass, "Rust integrals")
        compare(data["face_areas"], halves if path == copy else areas, "Rust individual area")
        compare(sum(data["inertia"], []), values("inertia"), "inertia", 1e-6)
    return meshes


def exchange(args, source, copy, n, mass):
    """Measure both independent readers after STEP export and check the analytic reference."""
    status, row = run(args.candidate, "--inspect-step", source, copy).splitlines()
    if status != "ok 1 0" or run(args.candidate, "--inspect-step", copy).strip() != status:
        raise ValueError((status, n))
    for data in (row, run(args.reference, "--measure-step", copy)):
        fields = data.split()
        if fields[:4] != ["body", str(4+4*n), str(6+6*n), str(4+2*n)]:
            raise ValueError(data)
        compare(map(float, fields[4:6]), mass[:2], "STEP exchange")
    return [abs(float(a)-b) for a, b in zip(row.split()[4:6], mass[:2], strict=True)]


def compare_source(args, source, copy, report, n, i, mass, areas):
    """Separate losses in the original STEP reader from errors in the new representation."""
    row = run(args.reference, "--measure-step", source).split()
    split = i & 1
    expected = [2+4*n+split, 3+6*n+split, 3+2*n]
    actual = list(map(int, row[1:4]))
    if row[0] != "body" or actual[0] != expected[0]:
        raise ValueError(row)
    lost = expected[2]-actual[2]
    if not 0 <= lost < n or expected[1]-actual[1] != lost:
        raise ValueError(row)
    errors = [target-float(value) for target, value in zip(mass[:2], row[4:6], strict=True)]
    compare(errors, [lost*areas[3], 0.], "source deficit in circular segments")
    report["max_error"] = list(map(max, report["max_error"], map(abs, errors)))
    if not lost:
        return
    record = json.loads(run(args.reference, "--patch-record", source))
    small = [a for a in record["face_areas"] if abs(a-areas[3]) <= 1e-8]
    if len(small) != n-lost:
        raise ValueError(("unexplained reference area difference", n, i))
    full = json.loads(run(args.reference, "--patch-record", copy))
    topology(full["record"], n, split, True)
    compare(full["face_areas"], [areas[0], areas[1]/2, areas[1]/2, *areas[2:]],
            "restored ledges")
    lines = run(args.candidate, "--patch-dense", source).splitlines()
    row, = [v for v in lines if v.startswith("areas ")]
    compare(map(float, row.split()[1:]), full["face_areas"], "narrow ledge mass")
    # Keep every spatial entity unchanged and vary only the declared STEP uncertainty.
    text = copy.read_text()
    wide = text.replace("LENGTH_MEASURE(1.E-7)", "LENGTH_MEASURE(0.001)")
    if text == wide:
        raise ValueError("missing STEP uncertainty")
    source.write_text(wide)
    reread = run(args.reference, "--measure-step", source).split()
    removed = 4+2*n-int(reread[3])
    compare(map(float, reread[4:6]), [mass[0]-removed*areas[3], mass[1]], "wide tolerance")
    status, row = run(args.candidate, "--inspect-step", source, copy).splitlines()
    if status != "ok 1 0" or int(row.split()[3]) != 4+2*n:
        raise ValueError("lost narrow ledge at coarse file uncertainty")
    compare(map(float, row.split()[4:6]), mass[:2], "coarse uncertainty")
    report["differences"].append(dict(count=n, index=i, missing_faces=lost,
                                      segment_mm2=areas[3], missing_mm2=errors[0],
                                      missing_on_coarse_export=removed))


def shared_support(args, path, copy, n, mass):
    """Reuse one underlying cylinder without introducing any same-face seam."""
    data = copy.read_text()
    first, second = re.findall(r"^(#\d+)=CYLINDRICAL_SURFACE", data, re.MULTILINE)
    data = re.sub(rf"^{second}=CYLINDRICAL_SURFACE.*\n", "", data, flags=re.MULTILINE)
    path.write_text(data.replace(f"),{second},", f"),{first},"))
    exchange(args, path, copy, n, mass)


def fitted_edges(args):
    """Sample actual spatial rails against the large cylinder in the upstream fillet."""
    path = args.solidcore/"crates/solidcore-step/tests/fixtures/discord-2026-10-30-fillet.step"
    data = json.loads(run(args.reference, "--fitted-record", path))
    record = data["record"]
    face, = [f for f in record["faces"] if f["surface"]["kind"] == "cylinder"
             and f["surface"]["radius"] > 300.]
    surface = face["surface"]
    frame = surface["frame"]
    steps = 8192
    rows = {}
    for use in face["loops"][0]["edges"]:
        edge = record["edges"][use["edge"]]
        curve = edge["curve"]
        if curve["kind"] != "spline":
            continue
        a, b = curve["knots"][0], curve["knots"][-1]
        error = 0.
        for i in range(steps+1):
            p = sample(curve, a+(b-a)*i/steps)
            delta = [x-y for x, y in zip(p, frame["origin"])]
            xy = [sum(x*y for x, y in zip(delta, frame[key])) for key in ("x_axis", "y_axis")]
            error = max(error, abs(math.hypot(*xy)-surface["radius"]))
        check(error, edge["tolerance"], "sampled radial gap")
        rows[use["edge"]] = dict(sampled_mm=error, tolerance_mm=edge["tolerance"])
    if len(rows) != 8:
        raise ValueError("missing fillet rails")
    return dict(edges=rows, intervals=steps, reference_gap_mm=data["gap"],
                status=run(args.candidate, "--inspect-step", path).strip())


def malformed(args, path):
    """Break the source seam, circle, wall, traversal and deck separation independently."""
    text = generate(10., 7., 20., .6)
    samples = [text.replace("#25,.F.", "#25,.T."), text.replace("#25,.F.", "#99999,.F."),
               text.replace("#83,10.0", "#83,10.1"), text.replace("#13,10.0", "#13,9.8"),
               text.replace("#54,.F.", "#54,.T."), generate(10., 7., 20., 1.8, count=2)]
    for sample in samples:
        path.write_text(sample)
        if sample == text or run(args.candidate, "--inspect-step", path).strip().split() not in (
                ["invalid", "0", "0"], ["unsupported", "0", "0"]):
            raise ValueError("malformed profile accepted")
    return len(samples)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("solidcore", type=Path)
    parser.add_argument("reference", type=Path)
    parser.add_argument("candidate", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--iterations", type=int, default=0)
    parser.add_argument("--random", type=int, default=0)
    args = parser.parse_args()
    rng = random.Random(2307)
    with tempfile.TemporaryDirectory() as tmp:
        path, copy = (Path(tmp)/name for name in ("source.step", "copy.step"))
        report = dict(rejected=malformed(args, path), cases={}, rotations=0, max_error=[0., 0.],
                      shared=0, fillet=fitted_edges(args),
                      source=dict(max_error=[0., 0.], differences=[]))
        for n in (1, 2, 3, 4, 5, 8, 16, 32):
            params = (10., 7., 20., 1.35/n)
            mass, areas = exact(*params, n)
            for split in (False, True):
                text = generate(*params, split, not split, n)
                path.write_text(text)
                errors = exchange(args, path, copy, n, mass)
                meshes = verify(args, path, copy, n, split, mass, areas)
                shared_support(args, path, copy, n, mass)
                report["shared"] += 1
                path.write_text(text)
                case = dict(errors=errors, mesh_triangles=meshes)
                if args.iterations and not split:
                    case["timing"] = timing(args.reference, args.candidate, path, args.iterations)
                report["cases"][f"{n}-{'split' if split else 'whole'}"] = case
                print(n, split, errors, meshes, flush=True)
            for i, matrix in enumerate(rotations(args.random)):
                radius = rng.uniform(5., 16.)
                low = rng.uniform(1., 8.)
                high = low+rng.uniform(1., 20.)
                params = (radius, low, high, rng.uniform(.4, 1.54)/n)
                mass, areas = exact(*params, n)
                text = generate(*params, bool(i & 1), bool(i & 2), n)
                path.write_text(rotated(text, matrix))
                errors = exchange(args, path, copy, n, mass)
                compare_source(args, path, copy, report["source"], n, i, mass, areas)
                report["max_error"] = list(map(max, report["max_error"], errors))
                report["rotations"] += 1
        args.output.write_text(json.dumps(report, indent=2)+"\n")


if __name__ == "__main__":
    main()
