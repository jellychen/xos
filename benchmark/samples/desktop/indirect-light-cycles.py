"""Render the indirect-light fixture with Blender or export its geometry and camera."""

import math
from pathlib import Path
import struct
import sys
import tempfile
import zlib

import bpy
from mathutils import Vector
import numpy as np


def ToBlender(point):
    """Rotate the Nerion Y-up world into Blender's Z-up world."""
    x, y, z = point
    return x, -z, y


def MakeMaterial(name, color, roughness, metallic=0.0, emission=None):
    """Set linear inputs matching the corresponding Nerion standard material."""
    material = bpy.data.materials.new(name)
    material.use_nodes = True
    surface = material.node_tree.nodes.get("Principled BSDF")
    surface.inputs["Base Color"].default_value = (*color, 1)
    surface.inputs["Roughness"].default_value = roughness
    surface.inputs["Metallic"].default_value = metallic
    if emission:
        surface.inputs["Emission Color"].default_value = (*emission, 1)
        surface.inputs["Emission Strength"].default_value = 4
    return material


def AddBox(name, position, size, material):
    """Place a unit box with the same center and dimensions as the native fixture."""
    bpy.ops.mesh.primitive_cube_add(size=1, location=ToBlender(position))
    box = bpy.context.object
    box.name = name
    box.scale = size[0], size[2], size[1]
    box.data.materials.append(material)


def AddMirror():
    """Match the rounded plate with a polished cap and a brushed perimeter."""
    half_width, half_length = 0.46, 0.805
    height, corner_radius, bevel = 0.05, 0.055, 0.032
    corner_steps, bevel_steps = 4, 3
    perimeter = 4 * (corner_steps + 1)
    centers = [(1, 1), (-1, 1), (-1, -1), (1, -1)]
    vertices, faces = [], []
    for strip in range(bevel_steps + 2):
        turn = (math.pi / 2) * max(0, strip - 1) / bevel_steps
        radius = corner_radius - bevel * (1 - math.cos(turn))
        y = 0 if strip == 0 else height - bevel * (1 - math.sin(turn))
        for corner, (sx, sz) in enumerate(centers):
            for step in range(corner_steps + 1):
                angle = (math.pi / 2) * (corner + step / corner_steps)
                x = sx * (half_width - corner_radius) + radius * math.cos(angle)
                z = sz * (half_length - corner_radius) + radius * math.sin(angle)
                vertices.append(ToBlender((x, y, z + 0.32)))
        if strip:
            lower, upper = (strip - 1) * perimeter, strip * perimeter
            for i in range(perimeter):
                following = (i + 1) % perimeter
                faces.append((lower + i, upper + i, upper + following, lower + following))
    faces.append(tuple(range(perimeter)))
    faces.append(tuple(reversed(range(len(vertices) - perimeter, len(vertices)))))
    mesh = bpy.data.meshes.new("Rounded mirror plate")
    mesh.from_pydata(vertices, [], faces)
    mesh.update()
    plate = bpy.data.objects.new(mesh.name, mesh)
    bpy.context.collection.objects.link(plate)
    mesh.materials.append(MakeMaterial("Brushed rim", (0.42, 0.48, 0.54), 0.6, 0.7))
    mesh.materials.append(MakeMaterial("Polished cap", (0.65, 0.71, 0.8), 0.18, 1.0))
    for face in mesh.polygons[:-2]:
        face.use_smooth = True
    mesh.polygons[-1].material_index = 1


def BuildScene():
    """Recreate the native demo and approximate its analytic ambient light with a sky."""
    bpy.ops.wm.read_factory_settings(use_empty=True)
    scene = bpy.context.scene
    AddBox("Floor", (0, -0.06, 0), (6.8, 0.12, 4.9),
           MakeMaterial("Lacquer", (0.43, 0.45, 0.49), 0.42))
    AddBox("Back wall", (0, 1.15, -2.3), (6.8, 2.3, 0.14),
           MakeMaterial("Paint", (0.43, 0.45, 0.49), 0.86))
    ceramic = MakeMaterial("Ceramic", (0.64, 0.65, 0.67), 0.68)
    AddBox("Tall receiver", (0, 0.53, -1.12), (0.91, 1.06, 0.8), ceramic)
    AddBox("Right receiver", (1.08, 0.24, 0.25), (0.71, 0.48, 0.77), ceramic)
    AddBox("Left receiver", (-0.83, 0.14, 0.57), (0.64, 0.28, 0.63), ceramic)
    warm = MakeMaterial("Warm emission", (0.09, 0.09, 0.09), 0.66, emission=(1, 0.055, 0.008))
    cool = MakeMaterial("Cool emission", (0.09, 0.09, 0.09), 0.66, emission=(0.004, 0.58, 1))
    AddBox("Warm light", (-1.53, 0.48, -1.39), (1.08, 0.96, 0.30), warm)
    AddBox("Cool light", (1.58, 0.56, -1.42), (0.98, 1.12, 0.30), cool)
    AddMirror()

    bpy.ops.object.light_add(type="SUN")
    sun = bpy.context.object
    sun.rotation_euler = (-Vector(ToBlender((-2.4, 5.0, 2.7)))).to_track_quat("-Z", "Y").to_euler()
    sun.data.energy = 0.48
    sun.data.angle = 0.07
    sun.data.color = (1, 0.91, 0.81)

    scene.world = bpy.data.worlds.new("Approximate studio fill")
    scene.world.use_nodes = True
    nodes = scene.world.node_tree.nodes
    background = nodes.get("Background")
    background.inputs["Color"].default_value = (0.75, 0.84, 1.0, 1)
    background.inputs["Strength"].default_value = 0.27 / math.pi
    visible = nodes.new("ShaderNodeBackground")
    visible.inputs["Color"].default_value = (0.012, 0.015, 0.022, 1)
    light_path = nodes.new("ShaderNodeLightPath")
    mix = nodes.new("ShaderNodeMixShader")
    links = scene.world.node_tree.links
    links.new(light_path.outputs["Is Camera Ray"], mix.inputs[0])
    links.new(background.outputs[0], mix.inputs[1])
    links.new(visible.outputs[0], mix.inputs[2])
    links.new(mix.outputs[0], nodes.get("World Output").inputs[0])

    bpy.ops.object.camera_add(location=ToBlender((1.05, 2.68, 5.65)))
    camera = bpy.context.object
    aim = Vector(ToBlender((0, 0.60, -0.48)))
    camera.rotation_euler = (aim - camera.location).to_track_quat("-Z", "Y").to_euler()
    camera.data.sensor_fit = "VERTICAL"
    camera.data.lens = camera.data.sensor_height / (2 * math.tan(math.radians(43 / 2)))
    camera.data.clip_start, camera.data.clip_end = 0.1, 30
    scene.camera = camera
    scene.render.engine = "CYCLES"
    scene.cycles.samples = 256
    scene.cycles.use_denoising = True
    scene.cycles.max_bounces = 12
    scene.render.resolution_x, scene.render.resolution_y = 960, 640
    scene.render.resolution_percentage = 100
    return scene


def WriteDisplayImage(image, destination):
    """Apply Nerion's ACES fit at exposure 1 and encode the resulting sRGB pixels as PNG."""
    width, height = image.size
    pixels = np.empty(width * height * 4, dtype=np.float32)
    image.pixels.foreach_get(pixels)
    linear = pixels.reshape(height, width, 4)[::-1, :, :3]
    input_matrix = np.array([[0.59719, 0.35458, 0.04823], [0.07600, 0.90834, 0.01566],
                             [0.02840, 0.13383, 0.83777]])
    output_matrix = np.array([[1.60475, -0.53108, -0.07367], [-0.10208, 1.10813, -0.00605],
                              [-0.00327, -0.07276, 1.07602]])
    color = (linear / 0.6) @ input_matrix.T
    numerator = color * (color + 0.0245786) - 0.000090537
    denominator = color * (0.983729 * color + 0.4329510) + 0.238081
    mapped = np.clip((numerator / denominator) @ output_matrix.T, 0, 1)
    encoded = np.where(mapped <= 0.0031308, 12.92 * mapped, 1.055 * mapped ** (1 / 2.4) - 0.055)
    rgb = np.rint(encoded * 255).astype(np.uint8)

    def Chunk(tag, payload):
        """Build one length-prefixed PNG chunk with a checked checksum."""
        return struct.pack(">I", len(payload)) + tag + payload + struct.pack(">I", zlib.crc32(tag + payload))

    header = struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)
    scanlines = b"".join(b"\0" + row.tobytes() for row in rgb)
    destination.write_bytes(b"\x89PNG\r\n\x1a\n" + Chunk(b"IHDR", header) + Chunk(b"sRGB", b"\0")
                            + Chunk(b"IDAT", zlib.compress(scanlines)) + Chunk(b"IEND", b""))


def ConfigureEevee(scene):
    """Enable screen-space indirect lighting and keep the comparison on Eevee's raster path."""
    scene.render.engine = "BLENDER_EEVEE"
    eevee = scene.eevee
    eevee.taa_render_samples = 64
    eevee.use_raytracing = True
    eevee.ray_tracing_method = "SCREEN"
    rays = eevee.ray_tracing_options
    rays.resolution_scale = "2"
    rays.use_denoise = True
    rays.denoise_spatial = rays.denoise_temporal = rays.denoise_bilateral = True
    eevee.use_fast_gi = True
    eevee.fast_gi_method = "GLOBAL_ILLUMINATION"


def Main():
    """Render a Cycles or Eevee reference, or export the reusable USD stage."""
    arguments = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
    mode = arguments[0] if len(arguments) == 2 else "--cycles"
    if mode in ("--cycles", "--eevee", "--export-usd") and len(arguments) == 2:
        arguments = arguments[1:]
    if len(arguments) != 1 or arguments[0].startswith("--"):
        raise SystemExit(
            "Usage: blender -b -P indirect-light-cycles.py -- [--cycles|--eevee] OUTPUT.png "
            "or --export-usd OUTPUT.usda")
    destination = Path(arguments[0]).resolve()
    destination.parent.mkdir(parents=True, exist_ok=True)
    scene = BuildScene()
    if mode == "--export-usd":
        if destination.suffix.lower() != ".usda":
            raise SystemExit("Use a .usda destination for the reusable comparison stage")
        # PreviewSurface materials and the scene camera travel with the mesh and sun.
        # The analytic fill and output transform are authored separately in each renderer.
        result = bpy.ops.wm.usd_export(
            filepath=str(destination), export_materials=True, export_lights=True,
            export_cameras=True, export_animation=False)
        if "FINISHED" not in result:
            raise RuntimeError("The comparison stage was not exported")
        return
    if mode == "--eevee":
        ConfigureEevee(scene)
    with tempfile.TemporaryDirectory(prefix="nerion-blender-") as directory:
        scene.render.image_settings.file_format = "OPEN_EXR"
        scene.render.filepath = str(Path(directory) / "reference.exr")
        bpy.ops.render.render(write_still=True)
        image = bpy.data.images.load(scene.render.filepath)
        WriteDisplayImage(image, destination)


if __name__ == "__main__":
    Main()
