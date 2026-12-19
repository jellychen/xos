"""Time Blender Knife Project and BMesh Bisect on the same unit sheets as ts-knife-perf."""

import bpy
import bmesh
import csv
import math
from mathutils import Quaternion
from pathlib import Path
import statistics
import sys
import time
import traceback


def sample(width, mode):
    """Execute one operation on a fresh mesh and measure its section before disposal."""
    ctx = bpy.context
    area = next(a for a in ctx.screen.areas if a.type == 'VIEW_3D')
    region = next(r for r in area.regions if r.type == 'WINDOW')
    space = area.spaces.active
    rv = space.region_3d
    rv.view_perspective = 'ORTHO'
    rv.view_rotation = Quaternion((1, 0, 0, 0))
    rv.view_location = (.5, .5, 0)
    rv.view_distance = 2
    y = (width // 2 + .375) / width
    with ctx.temp_override(area=area, region=region, space_data=space):
        rv.update()
        bpy.ops.object.select_all(action='DESELECT')
        grid = bpy.data.meshes.new('Unit grid')
        stride = width + 1
        points = [(i / width, j / width, 0) for j in range(stride) for i in range(stride)]
        faces = [(i, i + 1, i + stride + 1, i + stride)
                 for j in range(width) for i in range(stride * j, stride * j + width)]
        grid.from_pydata(points, [], faces)
        obj = bpy.data.objects.new('Target', grid)
        ctx.collection.objects.link(obj)
        obj.select_set(True)
        ctx.view_layer.objects.active = obj
        outline = bpy.data.meshes.new('Outline')
        outline.from_pydata([(-.25, y, 1), (1.25, y, 1)], [(0, 1)], [])
        wire = bpy.data.objects.new('Wire', outline)
        ctx.collection.objects.link(wire)
        ctx.view_layer.update()
        bpy.ops.object.mode_set(mode='EDIT')
        bpy.ops.mesh.select_all(action='DESELECT')
        wire.select_set(True)
        bm = bmesh.from_edit_mesh(grid)
        if mode == 'plane':
            geometry = [*bm.verts, *bm.edges, *bm.faces]
            begin = time.perf_counter_ns()
            bmesh.ops.bisect_plane(bm, geom=geometry, plane_co=(0, y, 0), plane_no=(0, 1, 0),
                                   dist=1e-6, clear_inner=False, clear_outer=False)
        else:
            begin = time.perf_counter_ns()
            bpy.ops.mesh.knife_project(cut_through=mode == 'through')
        elapsed = (time.perf_counter_ns() - begin) / 1e6
        bm = bmesh.from_edit_mesh(grid)
        counts = (len(bm.verts), len(bm.edges), len(bm.faces))
        expected = (stride * (stride + 1), 2 * width * stride + 2 * width + 1, width * stride)
        section = sorted(v.co.x for v in bm.verts if abs(v.co.y - y) < 2e-5)
        matched = (counts == expected and len(section) == stride and
                   all(abs(x - i / width) < 2e-5 for i, x in enumerate(section)))
        bpy.ops.object.mode_set(mode='OBJECT')
        for item in (wire, obj):
            data = item.data
            bpy.data.objects.remove(item, do_unlink=True)
            bpy.data.meshes.remove(data)
        return elapsed, counts, matched


def measure():
    """Write only independently measured Blender timings, including any mismatched outputs."""
    try:
        assert not bpy.data.filepath and '--factory-startup' in sys.argv
        for obj in bpy.context.scene.objects:
            obj.hide_set(True)
        destination = Path(sys.argv[sys.argv.index("--") + 1])
        with destination.open("w", newline="") as output:
            writer = csv.writer(output, lineterminator="\n")
            writer.writerow(("blender", "operation", "faces", "repeats", "median_ms", "max_ms",
                             "vertices_out", "edges_out", "faces_out", "section_matches"))
            for width, repeat in [(8, 11), (32, 11), (128, 7), (320, 5)]:
                for mode in ("visible", "through", "plane"):
                    sample(width, mode)
                    samples = [sample(width, mode) for _ in range(repeat)]
                    times, counts, matches = zip(*samples)
                    assert len(set(counts)) == 1 and all(map(math.isfinite, times))
                    writer.writerow((bpy.app.version_string, mode, width*width, repeat,
                                     statistics.median(times), max(times), *counts[0], all(matches)))
                    output.flush()
                    print(mode, width, statistics.median(times), all(matches), flush=True)
    except Exception:
        traceback.print_exc()
    finally:
        bpy.ops.wm.quit_blender()


if "--factory-startup" in sys.argv:
    bpy.app.timers.register(measure, first_interval=1)
