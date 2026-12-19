"""Check oriented Mirror results and every corner UV against an independent Blender capture."""

import hashlib
import json
from pathlib import Path
import subprocess
import sys

FIXTURE = Path(__file__).with_name("symmetry-reference.json")


def fingerprint(counts, polygons):
    """Ignore allocation order and the starting corner, retaining winding and multiplicity."""
    rings = []
    for polygon in polygons:
        ring = []
        for sample in polygon:
            scaled = tuple(int(value * 16) for value in sample)
            if len(sample) != 5 or any(a != b / 16 for a, b in zip(sample, scaled)):
                raise ValueError("Unexpected off-grid coordinate or UV")
            ring.append(scaled)
        rings.append(min(ring[i:] + ring[:i] for i in range(len(ring))))
    canonical = json.dumps([counts, sorted(rings)], separators=(",", ":"))
    return hashlib.sha256(canonical.encode()).hexdigest()


def capture(path):
    """Evaluate the native modifier on sixteenth-unit coordinates in a disposable scene."""
    import bpy

    cases = []
    for seed in range(96):
        axis = seed % 3
        positions = []
        for z in (0, 1):
            for x, y in ((0, 0), (1, 0), (1, 1), (0, 1)):
                p = [0, 0, 0]
                p[axis] = z * (1 + seed // 12)
                p[(axis + 1) % 3] = x + z * (1 - 2 * x) * (seed % 5) / 16
                p[(axis + 2) % 3] = y + z * (seed % 7) / 16
                positions.append(p)
        walls = [(i, (i + 1) % 4, 4 + (i + 1) % 4, i + 4) for i in range(4)]
        mesh = bpy.data.meshes.new("Control")
        mesh.from_pydata(positions, [], walls + [(4, 5, 6, 7)])
        uv = mesh.uv_layers.new()
        for face in mesh.polygons:
            for i in face.loop_indices:
                uv.data[i].uv = ((mesh.loops[i].vertex_index + 1) / 16, (face.index + 1) / 8)
        mesh.update()
        obj = bpy.data.objects.new("Control", mesh)
        bpy.context.scene.collection.objects.link(obj)
        modifier = obj.modifiers.new("Symmetry", "MIRROR")
        modifier.use_axis = tuple(i == axis for i in range(3))
        modifier.use_mirror_merge = True
        modifier.use_mirror_u = bool(seed // 3 % 2)
        modifier.use_mirror_v = bool(seed // 6 % 2)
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
    path.write_text(json.dumps({"blender": bpy.app.version_string, "cases": cases}, indent=2) + "\n")


def verify(program):
    """Compare all cases and fail on either omitted or unexpected records."""
    reference = json.loads(FIXTURE.read_text())
    lines = iter(subprocess.check_output([program, "--reference"], text=True).splitlines())
    count = 0
    for seed, expected in enumerate(reference["cases"]):
        counts = list(map(int, next(lines).split()))
        rings = []
        for _ in range(counts[2]):
            data = list(map(float, next(lines).split()))
            rings.append([data[i:i+5] for i in range(0, len(data), 5)])
            count += len(rings[-1])
        if fingerprint(counts, rings) != expected:
            raise ValueError(f"Symmetry differs at case {seed}")
    if next(lines, None) is not None or len(reference["cases"]) != 96:
        raise ValueError("Unexpected case count")
    print(f"Blender {reference['blender']}, 96 Mirror cases, {count} oriented UV corners")


if __name__ == "__main__":
    if "--" in sys.argv:
        capture(Path(sys.argv[sys.argv.index("--") + 1]))
    else:
        verify(sys.argv[1])
