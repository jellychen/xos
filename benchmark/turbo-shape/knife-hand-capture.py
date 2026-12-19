"""Replay Blender's modal Knife tool only inside a disposable factory-startup window."""

import bpy
import bmesh
import gzip
import json
import sys
import traceback
from pathlib import Path
from mathutils import Quaternion, Vector
from bpy_extras.view3d_utils import location_3d_to_region_2d, region_2d_to_location_3d


def run():
    """Record integer mouse coordinates as their actual object-space positions at the top face."""
    assert '--factory-startup' in sys.argv and '--enable-event-simulate' in sys.argv
    assert not bpy.data.filepath
    ctx = bpy.context
    window = ctx.window
    area = next(a for a in window.screen.areas if a.type == "VIEW_3D")
    region = next(r for r in area.regions if r.type == "WINDOW")
    space = area.spaces.active
    rv = space.region_3d
    for item in ctx.scene.objects:
        item.hide_set(True)
    rv.view_perspective = "ORTHO"
    rv.view_rotation = Quaternion((1, 0, 0, 0))
    rv.view_location = (0, 0, 0)
    rv.view_distance = 5
    area.tag_redraw()
    yield .25
    cases = []

    def event(kind, value, pt):
        window.event_simulate(type=kind, value=value, x=pt[0]+region.x, y=pt[1]+region.y)

    for i in range(24):
        y = (i // 2 - 5.5) * .072
        path = [(-1.25, y), (1.25, y+.19)] if i % 2 == 0 else [
            (-1.25, y), (-.35, y+.27), (.3, y-.12), (1.25, y+.14)]
        with ctx.temp_override(window=window, area=area, region=region):
            bpy.ops.mesh.primitive_cube_add()
            obj = ctx.active_object
            bpy.ops.object.mode_set(mode='EDIT')
            bpy.ops.mesh.select_all(action='DESELECT')
            rv.update()
            pixels = [tuple(round(v) for v in location_3d_to_region_2d(
                region, rv, Vector((x, y, 1)))) for x, y in path]
            samples = [list(region_2d_to_location_3d(region, rv, pt, Vector((0, 0, 1))))[:2]
                       for pt in pixels]
        event("MOUSEMOVE", "NOTHING", pixels[0])
        yield .06
        with ctx.temp_override(window=window, area=area, region=region):
            status = bpy.ops.mesh.knife_tool("INVOKE_DEFAULT", use_occlude_geometry=True,
                                             only_selected=False, wait_for_input=True)
            assert status == {'RUNNING_MODAL'}
        yield .03
        for pt in pixels:
            event("MOUSEMOVE", "NOTHING", pt)
            yield .03
            event("LEFTMOUSE", "PRESS", pt)
            event("LEFTMOUSE", "RELEASE", pt)
            yield .03
        event("RET", "PRESS", pixels[-1])
        event("RET", "RELEASE", pixels[-1])
        yield .08
        with ctx.temp_override(window=window, area=area, region=region):
            bm = bmesh.from_edit_mesh(obj.data)
            print("Knife", i, len(bm.verts), len(bm.edges), len(bm.faces), flush=True)
            assert len(bm.faces) > 6
            cases.append(dict(path=samples, closed=False, through=False,
                              vertices=[list(v.co) for v in bm.verts],
                              edges=[[list(v.co) for v in e.verts] for e in bm.edges],
                              faces=len(bm.faces), volume=bm.calc_volume(signed=True),
                              area=sum(f.calc_area() for f in bm.faces)))
            bpy.ops.object.mode_set(mode='OBJECT')
            bpy.data.objects.remove(obj, do_unlink=True)
        yield .05
    data = json.dumps(dict(blender=bpy.app.version_string, cases=cases)).encode()
    Path(__file__).with_name("knife-hand.json.gz").write_bytes(gzip.compress(data, mtime=0))


def dispatch():
    """Execute after viewport updates and finish only this isolated instance."""
    try:
        return next(steps)
    except StopIteration:
        print("Finished modal Knife samples", flush=True)
    except Exception:
        traceback.print_exc()
    bpy.ops.wm.quit_blender()


if "--factory-startup" in sys.argv and "--enable-event-simulate" in sys.argv:
    steps = run()
    bpy.app.timers.register(dispatch, first_interval=1)
