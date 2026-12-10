"""Render a matched 100-cube AO reference. Pass OUTPUT [--eevee] [--mixed] after Blender's --."""

import math
from pathlib import Path
import sys
import tempfile

import bpy
from mathutils import Vector
import numpy as np


def Build(mixed):
    """Populate a 10-by-10 grid with varied gaps, heights and contact distances."""
    bpy.ops.wm.read_factory_settings(use_empty=True)
    scene = bpy.context.scene
    material = bpy.data.materials.new("Neutral receiver")
    material.use_nodes = True
    material.node_tree.nodes["Principled BSDF"].inputs["Base Color"].default_value = (0.7, 0.7, 0.7, 1)
    for row in range(10):
        for col in range(10):
            size = 0.51 + 0.055 * ((col * 3 + row * 7) % 8)
            gap = 0.11 if (col + row * 2) % 9 == 0 else 0.0
            position = (col - 4.5, row - 4.5, size / 2 + gap)
            if mixed and (row + col) % 3 == 0:
                bpy.ops.mesh.primitive_uv_sphere_add(segments=24, ring_count=16, radius=size / 2,
                                                     location=position)
                for face in bpy.context.object.data.polygons:
                    face.use_smooth = True
            elif mixed and (row + col) % 3 == 1:
                # Floating plates expose false shadows beneath thin, disconnected surfaces.
                bpy.ops.mesh.primitive_cube_add(size=size, location=position)
                bpy.context.object.scale = (1, 0.7, 0.08)
            else:
                bpy.ops.mesh.primitive_cube_add(size=size, location=position)
            obj = bpy.context.object
            obj.rotation_euler.z = math.radians(5 * ((col + 2 * row) % 3 - 1))
            obj.data.materials.append(material)
    bpy.ops.mesh.primitive_plane_add(size=200)
    bpy.context.object.data.materials.append(material)
    bpy.ops.object.camera_add()
    scene.camera = bpy.context.object
    scene.camera.data.lens = 40
    scene.render.resolution_x, scene.render.resolution_y = 640, 400
    scene.render.resolution_percentage = 100
    return scene, material


def Main():
    """Export the neutral material then render linear AO visibility without direct or bounce light."""
    out = Path(sys.argv[sys.argv.index("--") + 1]).resolve()
    out.mkdir(parents=True, exist_ok=True)
    flags = sys.argv[sys.argv.index("--") + 2:]
    scene, material = Build("--mixed" in flags)
    nodes = material.node_tree.nodes
    ao = nodes.new("ShaderNodeAmbientOcclusion")
    ao.inputs["Distance"].default_value = 0.55
    ao.only_local = False
    ao.samples = 32
    emission = nodes.new("ShaderNodeEmission")
    links = material.node_tree.links
    links.new(ao.outputs["AO"], emission.inputs["Color"])
    surface = nodes["Material Output"].inputs["Surface"]
    engine = "eevee" if "--eevee" in flags else "cycles"
    scene.render.engine = "CYCLES" if engine == "cycles" else "BLENDER_EEVEE"
    scene.eevee.taa_render_samples = 64
    scene.cycles.samples = 64
    scene.cycles.use_adaptive_sampling = False
    scene.cycles.use_denoising = False
    scene.render.image_settings.file_format = "OPEN_EXR"
    scene.render.image_settings.color_depth = "32"
    with tempfile.TemporaryDirectory(prefix="cube-ao-") as scratch:
        for shot, eye in (("high", (6, -9, 11)), ("low", (3, -10, 3.4))):
            scene.camera.location = eye
            scene.camera.rotation_euler = (Vector((0, 0, 0.4)) - Vector(eye)).to_track_quat("-Z", "Y").to_euler()
            links.new(nodes["Principled BSDF"].outputs[0], surface)
            bpy.ops.export_scene.gltf(filepath=str(out / f"{shot}.glb"), export_cameras=True,
                                      export_animations=False)
            links.new(emission.outputs[0], surface)
            scene.render.filepath = str(Path(scratch) / f"{shot}.exr")
            bpy.ops.render.render(write_still=True)
            image = bpy.data.images.load(scene.render.filepath)
            w, h = image.size
            data = np.empty(w * h * 4, np.float32)
            image.pixels.foreach_get(data)
            np.save(out / f"{shot}-{engine}.npy", data.reshape(h, w, 4)[::-1, :, 0])
            bpy.data.images.remove(image)


if __name__ == "__main__":
    Main()
