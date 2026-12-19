"""Capture native BMesh edge bevels and compare complete oriented mesh boundaries."""

import gzip
import itertools
import json
import math
from pathlib import Path
import subprocess
import sys


FILE = Path(__file__).with_name("bevel-blender.json.gz")
MODES = ("OFFSET", "WIDTH", "DEPTH", "PERCENT", "ABSOLUTE")


def shapes():
    """Return oriented prism rings with a vertical test edge at corner zero."""
    for ring in (((0, 0), (3, 0), (3, 2), (0, 2)),
                 ((0, 0), (3, 0), (4, 2), (1, 2)),
                 ((0, 0), (3, 0), (2, 2), (-1, 2)),
                 ((0, 0), (3, 0), (1, 2))):
        n = len(ring)
        vertices = [(x, y, z) for z in (-1, 1) for x, y in ring]
        faces = [list(reversed(range(n))), list(range(n, 2*n))]
        for i in range(n):
            j = (i + 1) % n
            faces.append([i, j, n+j, n+i])
        yield vertices, faces, [0, n]


def capture():
    """Generate reference data only on explicit request inside Blender."""
    import bmesh
    import bpy

    records = []
    for shape, (points, rings, edge) in enumerate(shapes()):
        for mode, segments, profile in itertools.product(range(5), (1, 2, 3, 4, 5, 8, 16, 32),
                                                         (0., .125, .25, .35, .5, .625, .75, 1.)):
            mesh = bmesh.new()
            try:
                verts = [mesh.verts.new(p) for p in points]
                for ring in rings:
                    mesh.faces.new([verts[j] for j in ring])
                mesh.normal_update()
                selected = mesh.edges.get(tuple(verts[j] for j in edge))
                amount = 10. if mode == 3 else .25
                bmesh.ops.bevel(mesh, geom=[selected], offset=amount, offset_type=MODES[mode],
                                segments=segments, profile=profile, affect='EDGES', material=3)
                mesh.verts.index_update()
                vertices = [list(v.co) for v in mesh.verts]
                faces = [[f.material_index] + [v.index for v in f.verts] for f in mesh.faces]
                records.append([shape, mode, segments, profile, amount, vertices, faces])
            finally:
                mesh.free()
    data = dict(version=bpy.app.version_string, records=records)
    FILE.write_bytes(gzip.compress(json.dumps(data, separators=(",", ":")).encode(), mtime=0))
    print("Blender", data["version"], len(records), "native bevels")


def cycle(face):
    """Ignore the loop start but preserve direction and material assignment."""
    mat, *ring = face
    i = ring.index(min(ring))
    return mat, tuple(ring[i:] + ring[:i])


def compare(executable):
    """Check bijective vertex positions, oriented polygons and face materials."""
    reference = json.loads(gzip.decompress(FILE.read_bytes()))
    cases = reference["records"]
    meshes = list(shapes())
    script = []
    for shape, mode, segments, profile, amount, _, _ in cases:
        verts, rings, edge = meshes[shape]
        args = [mode, segments, profile, amount, len(verts), len(rings), *edge]
        for p in verts:
            args.extend(p)
        for f in rings:
            args.extend([len(f), *f])
        script.append(" ".join(map(str, args)))
    run = subprocess.run([executable, "--blender"], input="\n".join(script)+"\n", text=True,
                         stdout=subprocess.PIPE, check=True)
    errors, peak = [], 0.
    for case, data in zip(cases, run.stdout.splitlines(), strict=True):
        expected, rings = case[-2:]
        values = iter(data.split())
        n = int(next(values))
        if n != len(expected):
            errors.append((case[:4], "vertex count", n, len(expected)))
            continue
        mapping, distances = [], []
        for _ in range(n):
            p = tuple(float(next(values)) for _ in range(3))
            dist, k = min((math.dist(q, p), j) for j, q in enumerate(expected))
            mapping.append(k)
            distances.append(dist)
        actual = []
        for _ in range(int(next(values))):
            mat, size = int(next(values)), int(next(values))
            actual.append(cycle([mat] + [mapping[int(next(values))] for _ in range(size)]))
        assert next(values, None) is None
        worst = max(distances)
        if len(set(mapping)) != n or worst > 2e-6:
            errors.append((case[:4], "positions", worst))
        elif sorted(actual) != sorted(map(cycle, rings)):
            errors.append((case[:4], "face loops or materials"))
        else:
            peak = max(worst, peak)
    print(f'Blender {reference["version"]}, {len(cases) - len(errors)}/{len(cases)} matched, '
          f'peak distance among matches {peak:.8g}')
    if errors:
        from collections import Counter
        print(Counter((x[0][0], x[0][1], x[1]) for x in errors))
        print(*errors[:12], sep="\n")
        raise SystemExit(1)


if __name__ == "__main__":
    if "--capture" in sys.argv:
        capture()
    else:
        compare(sys.argv[1])
