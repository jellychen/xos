"""Replay the dense-tests.cc wave in a separate factory Blender 5.1 window.

Blender --factory-startup --disable-autoexec -p 0 0 1600 1000 \
    --python benchmark/sr3d/blender-dense.py -- 2240
"""
import math
import sys
import time
import traceback

import bpy
import numpy as np
from bpy_extras.view3d_utils import location_3d_to_region_2d


def wave(n):
    """Create the same indexed sheet as the Sr3D stroke benchmark."""
    axis = 300 * (np.arange(n, dtype="f") / (n - 1) - .5)
    xyz = np.empty((n * n, 3), dtype="f")
    xyz[:, 0] = np.tile(axis, n)
    xyz[:, 1] = np.repeat(axis, n)
    xyz[:, 2] = 10 * np.sin(xyz[:, 0] * .04) * np.cos(xyz[:, 1] * .04)
    mesh = bpy.data.meshes.new("Wave")
    mesh.vertices.add(n * n)
    mesh.vertices.foreach_set("co", xyz.ravel())
    base = np.arange(n * n, dtype="i").reshape(n, n)[:-1, :-1].ravel()
    ring = np.array([0, 1, n + 1, 0, n + 1, n], dtype="i")
    corners = (base[:, None] + ring[None, :]).ravel()
    mesh.loops.add(len(corners))
    mesh.loops.foreach_set("vertex_index", corners)
    mesh.polygons.add(len(corners) // 3)
    mesh.polygons.foreach_set("loop_start", np.arange(0, len(corners), 3, dtype="i"))
    mesh.update(calc_edges=True)
    mesh.polygons.foreach_set("use_smooth", np.ones(len(mesh.polygons), dtype="?"))
    return mesh, xyz


def replay(n, output=None):
    """Measure two synchronous operators, excluding mesh creation and drawing."""
    context = bpy.context
    window = context.window_manager.windows[0]
    area = next(a for a in window.screen.areas if a.type == "VIEW_3D")
    region = next(r for r in area.regions if r.type == "WINDOW")
    space = area.spaces.active
    view = space.region_3d
    space.clip_end = 5000
    space.overlay.show_overlays = False
    view.view_location = (0, 0, 0)
    view.view_distance = 235
    view.view_rotation = (1, 0, 0, 0)
    view.view_perspective = "ORTHO"
    view.update()
    center = location_3d_to_region_2d(region, view, (0, 0, 0))
    scale = (location_3d_to_region_2d(region, view, (100, 0, 0)).x - center.x) / 100
    # The replay radius was calibrated on macOS by checking the edited XY extent.
    size = round(scale * 52)
    with context.temp_override(window=window, area=area, region=region):
        bpy.ops.object.select_all(action="DESELECT")
        mesh, original = wave(n)
        obj = bpy.data.objects.new("Wave", mesh)
        context.scene.collection.objects.link(obj)
        context.view_layer.objects.active = obj
        obj.select_set(True)
        obj.use_mesh_mirror_x = False
        context.view_layer.update()
        bpy.ops.object.mode_set(mode="SCULPT")
        sculpt = context.scene.tool_settings.sculpt
        if not sculpt.brush or sculpt.brush.sculpt_brush_type != "DRAW":
            bpy.ops.brush.asset_activate(
                asset_library_type="ESSENTIALS",
                relative_asset_identifier="brushes/essentials_brushes-mesh_sculpt.blend/Brush/Draw",
            )
        brush = sculpt.brush
        brush.use_frontface = True
        brush.spacing = 10
        brush.use_pressure_size = False
        brush.use_pressure_strength = False
        for settings in (brush, sculpt.unified_paint_settings):
            settings.size = size
            settings.strength = .5
        print(bpy.app.version_string, len(mesh.polygons), brush.name, "size", size, flush=True)
    yield 2.0
    with context.temp_override(window=window, area=area, region=region):
        for y in (-25., 25.):
            entries = []
            for i in range(33):
                x = 5.2 * i - 84
                z = 10 * math.sin(x * .04) * math.cos(y * .04)
                mouse = (center.x + x * scale, center.y + y * scale)
                entries.append(dict(
                    name="", location=(x, y, z), mouse=mouse, mouse_event=mouse,
                    pressure=1., size=size, x_tilt=0., y_tilt=0., time=i / 32, is_start=i == 0,
                ))
            start = time.perf_counter()
            result = bpy.ops.sculpt.brush_stroke(stroke=entries, mode="NORMAL", override_location=False)
            print("Stroke ms", (time.perf_counter() - start) * 1000, result, flush=True)
            if "FINISHED" not in result:
                raise RuntimeError("Brush replay failed")
        bpy.ops.object.mode_set(mode="OBJECT")
        after = np.empty_like(original)
        mesh.vertices.foreach_get("co", after.ravel())
        changed = np.flatnonzero(np.abs(after[:, 2] - original[:, 2]) > 1e-5)
        extent = original[changed, :2]
        low, high = extent.min(axis=0), extent.max(axis=0)
        print("Displaced vertices", len(changed), "XY bounds", low, high, flush=True)
        if not np.allclose([low, high], [[-110, -51], [108.4, 51]], atol=2):
            raise RuntimeError("Incompatible brush coverage. Exclude these measurements.")
        if output is not None:
            # Match the row-major vertex order and native float format of dense-tests.cc.
            with open(output, "xb") as stream:
                (after - original).tofile(stream)


def run():
    """Use only a newly started benchmark process, never an open scene."""
    if "--factory-startup" not in sys.argv or "--" not in sys.argv or bpy.data.filepath:
        raise RuntimeError("Start a new factory Blender process with the grid side after --")
    args = sys.argv[sys.argv.index("--") + 1:]
    if len(args) not in (1, 2):
        raise ValueError("Expected a grid side and an optional new XYZ displacement file")
    n = int(args[0])
    if not 256 <= n <= 2240:
        raise ValueError("Expected between 256 and 2240 vertices per side")
    task = replay(n, args[1] if len(args) == 2 else None)

    def advance():
        try:
            return next(task)
        except StopIteration:
            print("Replay complete", flush=True)
        except Exception:
            traceback.print_exc()
        bpy.ops.wm.quit_blender()

    bpy.app.timers.register(advance, first_interval=1.0)


if __name__ == "__main__":
    run()
