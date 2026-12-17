"""Capture independent Blender Shrinkwrap results and compare all output coordinates."""

import csv
import json
import math
from pathlib import Path
import subprocess
import sys


FIXTURE = Path(__file__).with_name("shrink-wrap-reference.json")


def capture(path):
    """Evaluate a tilted planar target with both sides, weights, offsets and projection distances."""
    import bpy

    def sheet(name, positions):
        mesh = bpy.data.meshes.new(name)
        mesh.from_pydata(positions, [], [(0, 1, 2, 3)])
        mesh.update()
        obj = bpy.data.objects.new(name, mesh)
        bpy.context.scene.collection.objects.link(obj)
        return obj

    target = sheet("Reference", [(x, y, 0.25 * x - 0.125 * y)
                                 for x, y in ((-1, -1), (1, -1), (1, 1), (-1, 1))])
    modes = ["ON_SURFACE", "INSIDE", "OUTSIDE", "OUTSIDE_SURFACE", "ABOVE_SURFACE"]
    methods = ["NEAREST_SURFACEPOINT", "PROJECT", "NEAREST_VERTEX"]
    records = []
    for method in methods:
        for mode in modes[:1] if method == "NEAREST_VERTEX" else modes:
            for side in (1, -1):
                for weights in range(3):
                    obj = sheet("Source", [(x, y, side * 0.5 + 0.0625 * x)
                                           for x, y in ((-0.5, -0.5), (0.5, -0.5),
                                                        (0.5, 0.5), (-0.5, 0.5))])
                    mod = obj.modifiers.new("Project", "SHRINKWRAP")
                    mod.target = target
                    mod.wrap_method = method
                    mod.wrap_mode = mode
                    mod.offset = [0.0, 0.125, -0.0625][weights]
                    if weights:
                        group = obj.vertex_groups.new(name="Weights")
                        for index, weight in enumerate((0, 0.25, 0.75, 1)):
                            group.add([index], weight, 'REPLACE')
                        mod.vertex_group = group.name
                        mod.invert_vertex_group = weights == 2
                    if method == "PROJECT":
                        mod.use_project_z = True
                        mod.use_positive_direction = True
                        mod.use_negative_direction = True
                        mod.project_limit = 0.5 if weights == 1 else 0
                    evaluated = obj.evaluated_get(bpy.context.evaluated_depsgraph_get())
                    positions = [list(v.co) for v in evaluated.data.vertices]
                    records.append([methods.index(method), modes.index(mode), side, weights, positions])
                    bpy.data.objects.remove(obj, do_unlink=True)
    path.write_text(json.dumps({"blender": bpy.app.version_string, "cases": records}) + "\n")
    print(f"Captured {len(records)} Blender shrinkwrap cases")


def check(program):
    """Require the same ordered points and finite componentwise agreement."""
    data = json.loads(FIXTURE.read_text())
    rows = subprocess.check_output([program, "--reference"], text=True)
    worst = 0.0
    for row, record in zip(csv.reader(rows.splitlines()), data["cases"], strict=True):
        if list(map(int, row[:4])) != record[:4]:
            raise ValueError(f"Unexpected case {row[:4]}")
        expected = [component for point in record[4] for component in point]
        for value, reference in zip(map(float, row[4:]), expected, strict=True):
            delta = abs(value - reference)
            if not math.isfinite(delta) or delta > 1e-6:
                raise ValueError(f"Case {row[:4]} gave {value}, expected {reference}")
            worst = max(worst, delta)
    if len(data["cases"]) != 66:
        raise ValueError("Incomplete modifier coverage")
    print(f"Blender {data['blender']}, 66 Shrinkwrap cases, 264 vertices, max error {worst:.9g}")


if __name__ == "__main__":
    if "--" in sys.argv:
        capture(Path(sys.argv[sys.argv.index("--") + 1]))
    else:
        check(Path(sys.argv[1]).resolve())
