"""Render reference material charts in Blender, compare RGB in display space."""
import sys
from pathlib import Path

import bpy
import numpy as np
from mathutils import Vector


def setup():
    bpy.ops.wm.read_factory_settings(use_empty=True)
    scene = bpy.context.scene
    scene.world = bpy.data.worlds.new("Black")
    scene.world.color = (0, 0, 0)
    if scene.world.node_tree:
        scene.world.node_tree.nodes.get('Background').inputs['Strength'].default_value = 0
    scene.render.resolution_x = 384
    scene.render.resolution_y = 160
    scene.render.resolution_percentage = 100
    scene.render.image_settings.file_format = "PNG"
    scene.render.image_settings.color_depth = "8"
    scene.render.dither_intensity = 0
    scene.view_settings.view_transform = "Standard"
    bpy.ops.object.camera_add(location=(0, 0, 5))
    scene.camera = bpy.context.object
    scene.camera.data.type = "ORTHO"
    scene.camera.data.ortho_scale = 4.8
    bpy.ops.object.light_add(type="SUN", location=(-1, 2, 3))
    light = bpy.context.object
    light.rotation_euler = Vector((1, -2, -3)).to_track_quat("-Z", "Y").to_euler()
    light.data.energy = 2
    light.data.angle = 0
    for x, rough, metal in [(-1.55, .85, 0), (0, .35, 0), (1.55, .35, 1)]:
        bpy.ops.mesh.primitive_uv_sphere_add(segments=128, ring_count=64, radius=.68,
                                             location=(x, 0, 0))
        bpy.ops.object.shade_smooth()
        mat = bpy.data.materials.new("PBR")
        if not mat.node_tree:
            mat.use_nodes = True
        inputs = mat.node_tree.nodes.get("Principled BSDF").inputs
        inputs["Base Color"].default_value = (.72, .26, .08, 1)
        inputs["Roughness"].default_value = rough
        inputs["Metallic"].default_value = metal
        bpy.context.object.data.materials.append(mat)
    scene.cycles.samples = 64
    scene.cycles.max_bounces = 4
    scene.cycles.use_adaptive_sampling = False
    scene.cycles.use_denoising = False
    if hasattr(scene, "eevee") and hasattr(scene.eevee, "taa_render_samples"):
        scene.eevee.taa_render_samples = 64
    return scene


def compare(root, engine, names):
    path = root / (engine + ".png")
    if "--reuse" not in sys.argv:
        scene = setup()
        scene.render.engine = ("BLENDER_EEVEE_NEXT" if engine == "eevee" and
                               (4, 2) <= bpy.app.version[:2] < (5, 0) else
                               "BLENDER_EEVEE" if engine == "eevee" else "CYCLES")
        scene.render.filepath = str(path)
        bpy.ops.render.render(write_still=True)
    image = bpy.data.images.load(str(path), check_existing=False)
    image.colorspace_settings.name = "Non-Color"
    reference = np.array(image.pixels[:]).reshape(160, 384, 4)[::-1, :, :3] * 255
    y, x = np.mgrid[:160, :384] + .5
    masks = [(x - center)**2 + (y - 80)**2 < (80 * .68)**2 for center in (68, 192, 316)]
    if reference[0, 0].max() > 1:
        raise ValueError('Expected black world')
    for name in names:
        actual = np.fromfile(root / (name + ".rgba"), np.uint8).reshape(160, 384, 4)[:, :, :3]
        if any(reference[m].max() < 20 or actual[m].max() < 20 for m in masks):
            raise ValueError("Missing material in " + name)
        error = abs(reference - actual)
        print("RGB MAE/255", engine, name, "frame", round(error.mean(), 4),
              "materials", [round(float(error[m].mean()), 4) for m in masks])


root, *modes = sys.argv[sys.argv.index("--") + 1:]
for engine in ("eevee", "cycles"):
    names = [n for n in modes if not n.startswith("--") and
             (n in ("d3d12", "metal", "vulkan", "gles")) == (engine == "eevee")]
    if names:
        compare(Path(root), engine, names)
