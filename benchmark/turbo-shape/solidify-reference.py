"""Compare directed shell polygons with a Blender Solidify capture on a dyadic grid."""

import hashlib
import json
from pathlib import Path
import subprocess
import sys

FIXTURE = Path(__file__).with_name("solidify-reference.json")


def fingerprint(counts, polygons):
    """Retain winding and connectivity while allowing arbitrary cyclic origins and ordering."""
    rings = []
    vertices = set()
    for polygon in polygons:
        ring = []
        for point in polygon:
            grid = tuple(round(value * 256) for value in point)
            if len(point) != 3 or any(abs(a - b / 256) > 1e-6 for a, b in zip(point, grid)):
                raise ValueError(f"Coordinate outside grid tolerance at {point}")
            ring.append(grid)
            vertices.add(grid)
        rings.append(min(ring[i:] + ring[:i] for i in range(len(ring))))
    if len(vertices) != counts[0] or len(rings) != counts[2]:
        raise ValueError("Duplicate vertices or incomplete shell")
    payload = json.dumps([counts, sorted(rings)], separators=(",", ":"))
    return hashlib.sha256(payload.encode()).hexdigest()


def capture(path):
    """Evaluate sheets, open tubes, cups and closed boxes in a disposable scene."""
    import bpy

    cases = []
    for seed in range(96):
        shape = seed % 4
        w, d, h = 1 + seed // 4 / 16, 1 + seed % 7 / 8, 1 + seed % 5 / 4
        points = [(x, y, z) for z in (0, h) for x, y in ((0, 0), (w, 0), (w, d), (0, d))]
        walls = [(i, (i + 1) % 4, 4 + (i + 1) % 4, i + 4) for i in range(4)]
        if not shape:
            points = points[:4]
            walls = [(0, 1, 2, 3)]
        if shape >= 2:
            walls.append((3, 2, 1, 0))
        if shape == 3:
            walls.append((4, 5, 6, 7))
        mesh = bpy.data.meshes.new("Shell")
        mesh.from_pydata(points, [], walls)
        mesh.update()
        obj = bpy.data.objects.new("Shell", mesh)
        bpy.context.scene.collection.objects.link(obj)
        modifier = obj.modifiers.new("Shell", "SOLIDIFY")
        modifier.use_even_offset = True
        modifier.thickness = (1 + seed // 20) / 16
        modifier.offset = (seed // 4 % 5 - 2) / 2
        evaluated = obj.evaluated_get(bpy.context.evaluated_depsgraph_get())
        result = evaluated.to_mesh()
        counts = [len(result.vertices), len(result.edges), len(result.polygons)]
        rings = [[result.vertices[i].co[:] for i in face.vertices] for face in result.polygons]
        cases.append(fingerprint(counts, rings))
        evaluated.to_mesh_clear()
        bpy.data.objects.remove(obj, do_unlink=True)
        bpy.data.meshes.remove(mesh)
    path.write_text(json.dumps({"blender": bpy.app.version_string, "cases": cases}, indent=2) + "\n")


def verify(program):
    """Require the complete ordered sequence of independently captured cases."""
    reference = json.loads(FIXTURE.read_text())
    lines = iter(subprocess.check_output([program, "--reference"], text=True).splitlines())
    count = 0
    for seed, expected in enumerate(reference["cases"]):
        counts = list(map(int, next(lines).split()))
        rings = []
        for _ in range(counts[2]):
            data = list(map(float, next(lines).split()))
            rings.append([data[i:i+3] for i in range(0, len(data), 3)])
            count += len(rings[-1])
        if fingerprint(counts, rings) != expected:
            raise ValueError(f"Solidify differs at case {seed}")
    if next(lines, None) is not None or len(reference["cases"]) != 96:
        raise ValueError("Unexpected case count")
    print(f"Blender {reference['blender']}, 96 Solidify cases, {count} oriented corners")


if __name__ == "__main__":
    if "--" in sys.argv:
        capture(Path(sys.argv[sys.argv.index("--") + 1]))
    else:
        verify(sys.argv[1])
