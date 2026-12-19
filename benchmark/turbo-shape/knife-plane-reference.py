"""Capture Blender's plane cuts and compare complete oriented loops, including filled caps."""

import gzip
import json
import math
from pathlib import Path
import struct
import subprocess
import sys

FIXTURE = Path(__file__).with_suffix(".json.gz")


def f32(value):
    """Match single precision inputs before constructing either mesh."""
    return struct.unpack("f", struct.pack("f", value))[0]


def prism(path, dx=0):
    """Build one outward prism spanning both sides of the XY plane."""
    n = len(path)
    vertices = [[f32(x + dx), f32(y), z] for z in (-1, 1) for x, y in path]
    faces = [list(reversed(range(n)))]
    faces.extend([i, (i + 1) % n, n + (i + 1) % n, n + i] for i in range(n))
    faces.append(list(range(n, 2 * n)))
    return vertices, faces


def sources():
    """Include concave sections, non-axis-aligned walls and separated components."""
    square = [(-1, -1), (1, -1), (1, 1), (-1, 1)]
    yield prism(square)
    yield prism([(-2, -2), (2, -2), (2, 2), (1, 2), (1, -.5), (-1, -.5), (-1, 2), (-2, 2)])
    for degree in (3, 5, 12, 31):
        yield prism([(math.cos(i * math.tau / degree), math.sin(i * math.tau / degree))
                     for i in range(degree)])
    points, faces = prism(square, -2)
    more, extra = prism(square, 2)
    yield points + more, faces + [[i + len(points) for i in f] for f in extra]


def planes(model):
    """Include cuts through existing vertices and edges in addition to oblique cuts."""
    if model == 0:
        for normal in ((1, 1, 0), (1, 1, -2), (1, 0, 0)):
            yield [0, 0, 0], list(normal)
    if model == 1:
        yield [0, 1, 0], [0, 1, 0]
    for i in range(32):
        normal = [.67 * math.cos(i * .29), math.sin(.71 * i), .71 + .33 * math.cos(1.37 * i)]
        if model == 6:
            normal[0] *= .25
        yield list(map(f32, (.27 * math.sin(.37 * i), .16 * math.cos(i), .15 * math.sin(i)))), \
            list(map(f32, normal))


def capture():
    """Use factory-startup background Blender without accessing any open user scene."""
    import bpy
    import bmesh
    from mathutils import Vector

    assert bpy.app.background and "--factory-startup" in sys.argv
    data = {"blender": bpy.app.version_string, "cases": []}
    for model, (vertices, faces) in enumerate(sources()):
        for point, normal in planes(model):
            for mode in range(3):
                bm = bmesh.new()
                try:
                    vs = [bm.verts.new(p) for p in vertices]
                    for loop in faces:
                        bm.faces.new([vs[i] for i in loop])
                    bm.normal_update()
                    bmesh.ops.bisect_plane(bm, geom=[*bm.verts, *bm.edges, *bm.faces],
                                           dist=1e-6, plane_co=point, plane_no=Vector(normal).normalized(),
                                           clear_inner=mode == 1, clear_outer=mode == 2)
                    if mode:
                        boundary = [e for e in bm.edges if e.is_boundary]
                        bmesh.ops.holes_fill(bm, edges=boundary, sides=0)
                    bm.normal_update()
                    bm.verts.index_update()
                    if not all(e.is_manifold and e.is_contiguous for e in bm.edges):
                        raise ValueError(f"Unclosed Blender shell {model} {point} {mode}")
                    data["cases"].append(dict(model=model, point=point, normal=normal, mode=mode,
                                              vertices=[list(v.co) for v in bm.verts], edges=len(bm.edges),
                                              faces=[[v.index for v in f.verts] for f in bm.faces],
                                              volume=bm.calc_volume(signed=True)))
                finally:
                    bm.free()
    FIXTURE.write_bytes(gzip.compress(json.dumps(data, separators=(",", ":")).encode(), mtime=0))
    print("Captured", len(data["cases"]), "Blender sections")


def canonical(loop):
    """Ignore start corners and storage order while retaining face orientation."""
    offset = loop.index(min(loop))
    return tuple(loop[offset:] + loop[:offset])


def sections(program, samples):
    """Run model-space cuts with the same C++ validation for both sets of inputs."""
    lines = []
    for (points, faces), point, normal, mode in samples:
        values = [len(points), len(faces), mode, *point, *normal]
        for p in points:
            values.extend(p)
        for face in faces:
            values.extend([len(face), *face])
        lines.append(" ".join(map(str, values)))
    result = subprocess.check_output([program, "reference"], input="\n".join(lines) + "\n", text=True)
    return result.splitlines()


def combs(program):
    """Independently check many disjoint intervals on two concave faces of a solid."""
    samples = []
    sizes = []
    for n in (2, 3, 4, 5, 12, 31, 64, 128):
        path = [(0, -1), (2*n-1, -1)]
        for i in reversed(range(n)):
            path.extend([(2*i+1, 3), (2*i, 3)])
            if i:
                path.extend([(2*i, 0), (2*i-1, 0)])
        source = prism(path)
        for point, normal in [((0, 0, 0), (0, 1, 0)), ((0, 1, 0), (0, 1, 0)),
                              ((0, 0, 0), (0, 0, 1)), ((1, 0, 0), (1, 0, 0)),
                              ((0, 0, 0), (0, 1, 2)), ((1, 0, 0), (1, .13, -.56)),
                              ((0, 0, 0), (.001, .45, .75)), ((n, 0, 0), (.2, .5, .75))]:
            for mode in range(3):
                samples.append((source, point, normal, mode))
                sizes.append(n)
    for n, sample, row in zip(sizes, samples, sections(program, samples), strict=True):
        _, point, normal, mode = sample
        if row == "rejected":
            raise ValueError(f"Rejected comb with {n} teeth, {point}, {normal}, mode {mode}")
        values = iter(row.split())
        vertices, _, faces = (int(next(values)) for _ in range(3))
        volume = float(next(values))
        if point == (0, 1, 0) and mode == 1 and (vertices != 8*n or faces != 6*n):
            raise ValueError(f"Expected {n} individually sealed teeth")
        if mode == 0:
            total = 0
        else:
            total += volume
        if mode != 1 and abs((volume if mode == 0 else total) - 2*(5*n-1)) > 1e-4:
            raise ValueError(f"Incorrect volume for {n} teeth")
        distance = [sum((float(next(values)) - p)*d for p, d in zip(point, normal))
                    for _ in range(vertices)]
        for _ in range(faces):
            sides = [distance[int(next(values))] for _ in range(int(next(values)))]
            if (mode != 2 and min(sides) < -2e-5) and (mode == 1 or max(sides) > 2e-5):
                raise ValueError("Missed interval or negative-side face")
            if mode == 2 and max(sides) > 2e-5:
                raise ValueError("Positive-side face remains")
    print(f"{len(samples)} analytic comb sections, up to 128 disjoint intervals per polygon")


def compare(program):
    """Pass only source geometry and plane inputs to the implementation under test."""
    fixture = json.loads(gzip.decompress(FIXTURE.read_bytes()))
    cases = fixture["cases"]
    meshes = list(sources())
    results = sections(program, ((meshes[c["model"]], c["point"], c["normal"], c["mode"]) for c in cases))
    peak = volume = 0
    errors = []
    for i, (case, row) in enumerate(zip(cases, results, strict=True)):
        if row == "rejected":
            errors.append((i, "rejected"))
            continue
        tokens = iter(row.split())
        counts = tuple(int(next(tokens)) for _ in range(3))
        ref = case["vertices"]
        if counts != (len(ref), case["edges"], len(case["faces"])):
            errors.append((i, "counts", counts, (len(ref), case["edges"], len(case["faces"]))))
            continue
        deviation = abs(float(next(tokens)) - case["volume"])
        volume = max(volume, deviation)
        ids = []
        local = 0
        for _ in range(counts[0]):
            point = tuple(float(next(tokens)) for _ in range(3))
            d, index = min((math.dist(point, p), j) for j, p in enumerate(ref))
            ids.append(index)
            local = max(local, d)
        peak = max(peak, local)
        if len(set(ids)) != len(ref) or local > 2e-5 or deviation > 2e-5:
            errors.append((i, "geometry", local, deviation))
            continue
        actual = [canonical([ids[int(next(tokens))] for _ in range(int(next(tokens)))])
                  for _ in range(counts[2])]
        expected = list(map(canonical, case["faces"]))
        if list(tokens) or sorted(actual) != sorted(expected):
            errors.append((i, "oriented loops"))
    print(f"Blender {fixture['blender']} Bisect, {len(cases)-len(errors)}/{len(cases)} "
          f"identical oriented face sets, peak vertex distance {peak:.8g}, volume error {volume:.8g}")
    if errors:
        raise ValueError(errors[:15])


if __name__ == "__main__":
    if "--capture" in sys.argv:
        capture()
    else:
        compare(sys.argv[1])
        combs(sys.argv[1])
