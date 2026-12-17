"""Capture real Blender strokes in a factory process or verify a standalone native test binary."""

import argparse
import csv
import gzip
import io
import json
import math
import subprocess
import sys
from pathlib import Path

CASES = ("Draw", "Inflate/Deflate", "Draw Sharp", "Blob", "Crease Polish", "Crease Sharp",
         "Layer", "Mask", "Draw")
ASSET = "essentials_brushes-mesh_sculpt.blend"
FIXTURE = Path(__file__).with_name("sculpter-reference.json.gz")


def capture(output):
    """Run only inside an isolated Blender process. Save measurements without asset data."""
    import bpy
    from mathutils import Vector
    from bpy_extras.view3d_utils import location_3d_to_region_2d

    if not bpy.app.background or "--factory-startup" not in sys.argv:
        raise RuntimeError("Use --background --factory-startup in a separate Blender process")
    context = bpy.context
    area = next(item for item in context.screen.areas if item.type == "VIEW_3D")
    region = next(item for item in area.regions if item.type == "WINDOW")
    # Read defaults before the temporary strength overrides on linked brush IDs.
    library = Path(bpy.utils.resource_path("LOCAL")) / "datafiles" / "assets" / "brushes" / ASSET
    with bpy.data.libraries.load(str(library), assets_only=True) as (source, target):
        names = list(source.brushes)
        target.brushes = names.copy()
    presets = {key.strip(): [item.sculpt_brush_type, item.strength]
               for key, item in zip(names, target.brushes, strict=True)}

    records = []
    for strength in (0.25, 0.5, 0.75):
        for index, name in enumerate(CASES):
            bpy.ops.mesh.primitive_grid_add(x_subdivisions=64, y_subdivisions=64, size=2)
            mesh_object = context.object
            mesh_object.use_mesh_mirror_x = index == len(CASES) - 1
            center = (0.5 if mesh_object.use_mesh_mirror_x else 0.0, 0.0, 0.0)
            with context.temp_override(area=area, region=region):
                # Headless sculpt operators need a real undo stack and a VIEW_3D region.
                bpy.ops.ed.undo_push(message="Grid")
                bpy.ops.object.mode_set(mode="SCULPT")
                bpy.ops.brush.asset_activate(
                    asset_library_type="ESSENTIALS",
                    relative_asset_identifier=f"brushes/{ASSET}/Brush/{name}")
                settings = context.tool_settings.sculpt
                brush = settings.brush
                if brush.name != name:
                    raise RuntimeError(f"Failed to activate {name}")
                for owner in (brush, settings.unified_paint_settings):
                    owner.use_locked_size = "SCENE"
                    owner.unprojected_size = 1.0
                brush.strength = strength
                brush.use_pressure_size = False
                mouse = location_3d_to_region_2d(region, context.region_data, Vector(center))
                sample = dict(name="", mouse=mouse, mouse_event=mouse, location=center,
                              pressure=1.0, is_start=True, size=64.0, time=0.0,
                              x_tilt=0.0, y_tilt=0.0)
                bpy.ops.ed.undo_push(message="Stroke")
                result = bpy.ops.sculpt.brush_stroke(
                    stroke=[sample], mode="NORMAL", override_location=False)
                if "FINISHED" not in result:
                    raise RuntimeError(f"{name} failed to finish")
                bpy.ops.object.mode_set(mode="OBJECT")
                data = [list(v.co) for v in mesh_object.data.vertices]
                if name == "Mask":
                    for point, attr in zip(data, mesh_object.data.attributes[".sculpt_mask"].data,
                                           strict=True):
                        point[2] = attr.value
                records.append([index, strength, data])
                bpy.ops.object.delete(use_global=False)

    data = dict(version=bpy.app.version_string, presets=presets, records=records)
    raw = json.dumps(data, separators=(",", ":"), sort_keys=True).encode()
    output.write_bytes(gzip.compress(raw, mtime=0))
    print(f"Blender {data['version']}, {len(presets)} presets, {len(records)} captured strokes")


def verify(program, fixture):
    """Require matching presets, settings, vertex order and individual coordinate errors."""
    data = json.loads(gzip.decompress(fixture.read_bytes()))
    raw = subprocess.check_output([program, "--reference"], text=True)
    rows = csv.reader(io.StringIO(raw))
    seen = set()
    for _ in data["presets"]:
        label, name, kind, strength = next(rows)
        family, expected = data["presets"][name]
        if label != "preset" or name in seen or kind != family or abs(float(strength) - expected) > 1e-6:
            raise ValueError(f"Preset mismatch for {name}")
        seen.add(name)
    worst = {}
    count = 0
    for index, strength, points in data["records"]:
        if next(rows) != ["case", str(index), f"{strength:.2f}"] or len(points) != 4225:
            raise ValueError("Missing samples or incorrect stroke order")
        name = CASES[index] if index + 1 < len(CASES) else "Draw X mirror"
        for point in points:
            for measured, expected in zip(next(rows), point, strict=True):
                delta = abs(float(measured) - expected)
                if not math.isfinite(delta):
                    raise ValueError(f"Nonfinite result for {name}")
                worst[name] = max(worst.get(name, 0), delta)
            count += 1
    if next(rows, None) is not None or len(data["records"]) != 3 * len(CASES):
        raise ValueError("Unexpected number of reference cases")
    print(f"Blender {data['version']}, {len(seen)} presets, {count} vertex samples")
    for name, error in worst.items():
        print(f"{name}: max error {error:.9g}")
    if max(worst.values()) > 1e-6:
        raise ValueError("Brush comparison exceeded 1e-6")


if __name__ == "__main__":
    if "--" in sys.argv:
        capture(Path(sys.argv[sys.argv.index("--") + 1]))
    else:
        parser = argparse.ArgumentParser(description=__doc__)
        parser.add_argument("program", type=Path)
        parser.add_argument("--fixture", type=Path, default=FIXTURE)
        args = parser.parse_args()
        verify(args.program.resolve(), args.fixture)
