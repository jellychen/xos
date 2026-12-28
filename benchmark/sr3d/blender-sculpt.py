"""Measure Blender factory sculpt tools without opening a user file or touching preferences."""
import json
import math
import sys
from pathlib import Path

import bpy
from bpy_extras.view3d_utils import location_3d_to_region_2d
from mathutils import Vector

ASSET = "essentials_brushes-mesh_sculpt.blend"
PROPERTIES = ("sculpt_brush_type", "strength", "spacing", "use_pressure_size",
              "use_pressure_strength", "direction", "stroke_method", "falloff_shape",
              "cloth_deform_type", "deform_target", "use_frontface", "use_grab_active_vertex",
              "use_grab_silhouette", "elastic_deform_type", "boundary_deform_type",
              "pose_deform_type", "use_accumulate", "plane_trim", "hardness", "tip_roundness")


def sample_grid(context, contrast):
    """Same non-planar gridded surface, colored vertices and active mask-free mesh as the C++ case."""
    bpy.ops.mesh.primitive_grid_add(x_subdivisions=32, y_subdivisions=32, size=2)
    item = context.object
    mesh = item.data
    item.use_mesh_mirror_x = False
    attr = mesh.color_attributes.new(name="Color", type="FLOAT_COLOR", domain="POINT")
    mesh.color_attributes.active_color_index = 0
    for vert in mesh.vertices:
        x, y, _ = vert.co
        vert.co.z = .09 * math.sin(7*x) * math.sin(7*y)
        attr.data[vert.index].color = (.45 + .3*x, .5 + .3*y,
            (.1 if x<.125 else .9) if contrast else .3, 1)
    mesh.update()
    return item


def capture(context, name, area, region):
    item = sample_grid(context, name.strip() in ("Sharpen","Blend Hard","Blend Soft","Blend Square","Blur","Smear","Paint Blend"))
    if "Multires" in name:
        modifier = item.modifiers.new("Sculpt detail", "MULTIRES")
        bpy.ops.object.multires_subdivide(modifier=modifier.name, mode="SIMPLE")
        modifier.sculpt_levels = 1
    with context.temp_override(area=area, region=region):
        bpy.ops.ed.undo_push(message="Surface")
        bpy.ops.object.mode_set(mode="SCULPT")
        bpy.ops.brush.asset_activate(asset_library_type="ESSENTIALS",
            relative_asset_identifier=f"brushes/{ASSET}/Brush/{name}")
        sculpt = context.tool_settings.sculpt
        brush = sculpt.brush
        if brush.name.strip() != name.strip():
            raise RuntimeError(f"Unexpected activation {name} -> {brush.name}")
        for owner in (brush, sculpt.unified_paint_settings):
            owner.use_locked_size = "SCENE"
            owner.unprojected_size = 1.0
        brush.strength = .5
        brush.use_pressure_size = False
        brush.color = (1, 0, 0)
        if hasattr(sculpt.unified_paint_settings, "color"):
            sculpt.unified_paint_settings.color = (1, 0, 0)
        stroke = []
        for i in range(5):
            y = -.875 if "Boundary" in name else 0.
            center = (i / 16, y, .09 * math.sin(7*i/16) * math.sin(7*y))
            mouse = location_3d_to_region_2d(region, context.region_data, Vector(center))
            stroke.append(dict(name="", mouse=mouse, mouse_event=mouse, location=center,
                pressure=1., is_start=i == 0, size=64., time=i / 60., x_tilt=0., y_tilt=0.))
        bpy.ops.ed.undo_push(message="Stroke")
        status = bpy.ops.sculpt.brush_stroke(stroke=stroke, mode="NORMAL", override_location=False)
        bpy.ops.object.mode_set(mode="OBJECT")
        data = item.data
        colors = data.color_attributes.active_color
        masks = data.attributes.get(".sculpt_mask")
        sets = data.attributes.get(".sculpt_face_set")
        record = dict(status=sorted(status), verts=[list(v.co) for v in data.vertices],
                      color=[list(point.color)[:3] for point in colors.data] if colors else [],
                      mask=[p.value for p in masks.data] if masks else [],
                      sets=[p.value for p in sets.data] if sets else [])
        bpy.ops.object.delete(use_global=False)
        return record


def main():
    if not bpy.app.background or "--factory-startup" not in sys.argv:
        raise RuntimeError("Run in a separate factory background instance")
    output = Path(sys.argv[sys.argv.index("--")+1])
    context = bpy.context
    area = next(a for a in context.screen.areas if a.type == "VIEW_3D")
    region = next(r for r in area.regions if r.type == "WINDOW")
    library = Path(bpy.utils.resource_path("LOCAL")) / "datafiles" / "assets" / "brushes" / ASSET
    with bpy.data.libraries.load(str(library), assets_only=True) as (source, target):
        names = list(source.brushes)
        target.brushes = names.copy()
    properties = {name.strip(): {key: getattr(asset, key, None) for key in PROPERTIES}
                  for name, asset in zip(names, target.brushes, strict=True)}
    ops = [op for op in dir(bpy.ops.sculpt) if not op.startswith("_")]
    other = {group: [op for op in dir(getattr(bpy.ops, group))
                     if any(k in op for k in ("mask", "face_set", "voxel_remesh", "multires", "sculpt"))]
             for group in ("paint", "mesh", "object")}
    import hashlib
    key=hashlib.sha256(Path(__file__).read_bytes()+bpy.app.build_hash).hexdigest()
    records = {}
    parts = output.with_suffix(".samples")
    parts.mkdir(exist_ok=True)
    data = dict(version=bpy.app.version_string, hash=bpy.app.build_hash.decode(), operators=ops,
                related=other, presets=properties, results=records)
    output.write_text(json.dumps(data))
    for index, name in enumerate(names):
        path = parts / (str(index)+".json")
        if path.exists():
            previous = json.loads(path.read_text())
            if previous["name"]!=name or previous["key"]!=key:
                raise RuntimeError("Remove obsolete sample directory before changing fixtures")
            records[name.strip()] = previous["record"]
            continue
        print(index, name, flush=True)
        path.write_text(json.dumps(dict(name=name,key=key,record=dict(error="Blender stopped before the sample was returned"))))
        try:
            records[name.strip()] = capture(context, name, area, region)
        except (RuntimeError, TypeError, AttributeError, ValueError) as exc:
            records[name.strip()] = dict(error=str(exc))
            print(exc, flush=True)
            if context.mode != "OBJECT":
                bpy.ops.object.mode_set(mode="OBJECT")
            if context.object:
                bpy.ops.object.delete(use_global=False)
        path.write_text(json.dumps(dict(name=name,key=key,record=records[name.strip()])))
        if index % 10 == 9:
            output.write_text(json.dumps(data))
    output.write_text(json.dumps(data))


if __name__ == "__main__":
    main()
