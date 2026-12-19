"""Compare rigid array members, welded edges and oriented UV samples with Blender Array."""

import hashlib
import json
import math
from pathlib import Path
import subprocess
import sys

FIXTURE = Path(__file__).with_name("array-reference.json")
COUNT = 128


def fingerprint(counts, polygons):
    """Accept cyclic shifts and storage reordering but preserve direction and multiplicity."""
    rings = []
    vertices = set()
    for polygon in polygons:
        ring = []
        for sample in polygon:
            grid = tuple(round(value * 64) for value in sample)
            if len(sample) != 5 or any(abs(a - b / 64) > 1e-5 for a, b in zip(sample, grid)):
                raise ValueError(f"Sample outside fixture grid at {sample}")
            ring.append(grid)
            vertices.add(grid[:3])
        rings.append(min(ring[i:] + ring[:i] for i in range(len(ring))))
    if len(vertices) != counts[0] or len(rings) != counts[2]:
        raise ValueError(f"Nonunique points or missing array faces in {counts}")
    payload = json.dumps([counts, sorted(rings)], separators=(",", ":"))
    return hashlib.sha256(payload.encode()).hexdigest()


def control(seed):
    """Generate boxes, an open panel and an uncapped quarter of a rectangular ring."""
    kind = seed % 4
    w, d, h = 1 + seed // 4 % 5 / 8, 1 + seed // 8 % 7 / 16, 1 + seed // 12 / 16
    base = [(0, 0), (w, 0), (w, d), (0, d)]
    if kind == 1:
        return [(x, y, 0) for x, y in base], [(0, 1, 2, 3)]
    sides = [(i, (i+1) % 4, (i+1) % 4 + 4, i+4) for i in range(4)]
    if kind == 3:
        return ([(3+x, 0, -y) for x, y in base] + [(0, 3+x, -y) for x, y in base], sides)
    origin = 3 if kind == 2 else 0
    return ([(origin+x, y, z) for z in (0, h) for x, y in base],
            [(0, 3, 2, 1)] + sides + [(4, 5, 6, 7)])


def capture(path):
    """Evaluate Blender's built-in array in a disposable background scene."""
    import bpy

    pivot = bpy.data.objects.new("Axis", None)
    pivot.rotation_euler.z = math.pi / 2
    bpy.context.scene.collection.objects.link(pivot)
    cases = []
    for seed in range(COUNT):
        kind = seed % 4
        points, faces = control(seed)
        mesh = bpy.data.meshes.new("Unit")
        mesh.from_pydata(points, [], faces)
        layer = mesh.uv_layers.new()
        for face in mesh.polygons:
            for i in face.loop_indices:
                layer.data[i].uv = ((mesh.loops[i].vertex_index + 1) / 16, (face.index + 1) / 16)
        mesh.update()
        obj = bpy.data.objects.new("Unit", mesh)
        bpy.context.scene.collection.objects.link(obj)
        modifier = obj.modifiers.new("Pattern", "ARRAY")
        modifier.count = 4 if kind >= 2 else 2 + seed // 12 % 5
        modifier.use_relative_offset = kind < 2
        modifier.use_constant_offset = kind == 0
        if kind == 0:
            axis = seed // 4 % 3
            sign = -1 if seed // 16 % 2 else 1
            modifier.relative_offset_displace = [sign if i == axis else 0 for i in range(3)]
            modifier.constant_offset_displace = [sign / 4 if i == axis else 0 for i in range(3)]
        if kind >= 2:
            modifier.use_object_offset = True
            modifier.offset_object = pivot
        modifier.use_merge_vertices = kind in (1, 3)
        modifier.use_merge_vertices_cap = kind == 3
        modifier.merge_threshold = 1e-5
        modifier.offset_u = (seed // 4 % 5 - 2) / 16
        modifier.offset_v = (seed // 20 % 5 - 2) / 16
        evaluated = obj.evaluated_get(bpy.context.evaluated_depsgraph_get())
        result = evaluated.to_mesh()
        counts = [len(result.vertices), len(result.edges), len(result.polygons)]
        rings = [[(*result.vertices[result.loops[i].vertex_index].co,
                   *result.uv_layers.active.data[i].uv) for i in face.loop_indices]
                 for face in result.polygons]
        cases.append(fingerprint(counts, rings))
        evaluated.to_mesh_clear()
        bpy.data.objects.remove(obj, do_unlink=True)
        bpy.data.meshes.remove(mesh)
    bpy.data.objects.remove(pivot, do_unlink=True)
    path.write_text(json.dumps({"blender": bpy.app.version_string, "cases": cases}, indent=2) + "\n")


def verify(program):
    """Reject mismatched geometry or incomplete captures, including missing final members."""
    fixture = json.loads(FIXTURE.read_text())
    records = iter(subprocess.check_output([program, "--reference"], text=True).splitlines())
    corners = 0
    for seed, expected in enumerate(fixture["cases"]):
        counts = list(map(int, next(records).split()))
        rings = []
        for _ in range(counts[2]):
            data = list(map(float, next(records).split()))
            rings.append([data[i:i+5] for i in range(0, len(data), 5)])
            corners += len(rings[-1])
        if fingerprint(counts, rings) != expected:
            raise ValueError(f"Array mismatch at seed {seed}")
    if next(records, None) is not None or len(fixture["cases"]) != COUNT:
        raise ValueError("Incomplete array corpus")
    print(f"Blender {fixture['blender']}, {COUNT} Array cases, {corners} oriented UV corners")


if __name__ == "__main__":
    if "--" in sys.argv:
        capture(Path(sys.argv[sys.argv.index("--") + 1]))
    else:
        verify(sys.argv[1])
