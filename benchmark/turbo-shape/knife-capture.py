"""Run inside a fresh Blender window with a live 3D region to capture Knife Project."""
import bpy
import bmesh
import gzip
import json
import math
import sys
import traceback
from pathlib import Path
from mathutils import Quaternion

PERSPECTIVE = "--perspective" in sys.argv
DESTINATION = Path(__file__).with_name(
    "knife-perspective.json.gz" if PERSPECTIVE else "knife-reference.json.gz"
)


def cut(path, closed, through):
    """Project a wire onto an unmodified cube and capture the resulting edges and corners."""
    ctx = bpy.context
    area = next(a for a in ctx.screen.areas if a.type == 'VIEW_3D')
    region = next(r for r in area.regions if r.type == 'WINDOW')
    rv = area.spaces.active.region_3d
    rv.view_perspective = 'PERSP' if PERSPECTIVE else 'ORTHO'
    rv.view_rotation = Quaternion((1, 0, 0, 0))
    rv.view_location = (0, 0, 0)
    rv.view_distance = 5 if PERSPECTIVE else 4
    with ctx.temp_override(area=area, region=region, space_data=area.spaces.active):
        rv.update()
        bpy.ops.object.select_all(action='DESELECT')
        bpy.ops.mesh.primitive_cube_add()
        obj = ctx.active_object
        me = bpy.data.meshes.new('Outline')
        edges = [(i, (i + 1) % len(path)) for i in range(len(path) - (not closed))]
        me.from_pydata([(x, y, 2) for x, y in path], edges, [])
        wire = bpy.data.objects.new('Knife', me)
        ctx.collection.objects.link(wire)
        ctx.view_layer.update()
        bpy.ops.object.mode_set(mode='EDIT')
        bpy.ops.mesh.select_all(action='DESELECT')
        wire.select_set(True)
        result = bpy.ops.mesh.knife_project(cut_through=through)
        assert 'FINISHED' in result
        bm = bmesh.from_edit_mesh(obj.data)
        record = dict(path=path, closed=closed, through=through,
                      vertices=[list(v.co) for v in bm.verts],
                      edges=[[list(v.co) for v in e.verts] for e in bm.edges],
                      faces=len(bm.faces), volume=bm.calc_volume(signed=True),
                      area=sum(f.calc_area() for f in bm.faces))
        if PERSPECTIVE:
            record["eye"] = list(rv.view_matrix.inverted().translation)
        bpy.ops.object.mode_set(mode='OBJECT')
        for item in (wire, obj):
            bpy.data.objects.remove(item, do_unlink=True)
        return record


def capture():
    """Evaluate screen-space strokes and outlines once projection matrices are initialized."""
    try:
        assert not bpy.data.filepath and '--factory-startup' in sys.argv
        for item in bpy.context.scene.objects:
            item.hide_set(True)
        cases = []
        for i in range(16):
            y = (i - 7.5) * .06
            for path, closed in [
                    ([(-1.5, y), (1.5, y + .12)], False),
                    ([(-1.25, y), (-.34, y + .24), (.35, y - .1), (1.25, y)], False),
                    ([(.43 * math.cos(j * math.tau / (3 + i % 7)),
                       .32 * math.sin(j * math.tau / (3 + i % 7)) + y)
                      for j in range(3 + i % 7)], True)]:
                for through in (False, True):
                    cases.append(cut(path, closed, through))
        record = json.dumps(dict(blender=bpy.app.version_string, cases=cases)) + "\n"
        DESTINATION.write_bytes(gzip.compress(record.encode(), mtime=0))
        print("Knife Project", len(cases), "cases", flush=True)
    except Exception:
        traceback.print_exc()
    finally:
        bpy.ops.wm.quit_blender()


bpy.app.timers.register(capture, first_interval=1)
