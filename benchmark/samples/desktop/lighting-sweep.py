"""Render matched Cycles and Eevee fixtures with Blender --background --python lighting-sweep.py -- DIR."""

import math
from pathlib import Path
import runpy
import sys
import tempfile

import bpy

studio = runpy.run_path(str(Path(__file__).with_name("material-light-reference.py")))
room = studio["room"]
material, box, light = studio["MakeMaterial"], studio["AddBox"], studio["Light"]

# Vary illumination independently of the geometry. Matching pairs test whether a
# change generalizes to the same room with an entirely different incident field.
CASES = {
    "side-panel": ("objects", "area", None),
    "low-sun": ("objects", "sun", None),
    "warm-point": ("objects", "point", None),
    "blue-spot": ("objects", "spot", None),
    "steps": ("steps", "area", None),
    "steps-sun": ("steps", "sun", None),
    "studio": ("objects", None, "studio"),
    "interior": ("objects", None, "interior"),
    "forest": ("objects", None, "forest"),
    "night": ("steps", "area", "night"),
    "sunrise": ("steps", None, "sunrise"),
    "courtyard": ("metal", None, "courtyard"),
}


def Environment(scene, name, destination):
    """Round-trip the exact same linear RGBE panorama for the native and Blender paths."""
    worlds = Path(bpy.utils.system_resource("DATAFILES", path="studiolights/world"))
    panorama = bpy.data.images.load(str(worlds / f"{name}.exr"))
    # Force the lazy EXR read before switching the destination to a new file.
    if not len(panorama.pixels):
        raise RuntimeError(f"Could not decode {panorama.filepath}")
    panorama.file_format = "HDR"
    panorama.filepath_raw = str(destination)
    panorama.save()
    bpy.data.images.remove(panorama)
    tree = scene.world.node_tree
    texture = tree.nodes.new("ShaderNodeTexEnvironment")
    texture.image = bpy.data.images.load(str(destination))
    background = tree.nodes.get("Background")
    tree.links.new(texture.outputs["Color"], background.inputs["Color"])
    background.inputs["Strength"].default_value = 1.0


def Shot(geometry, lamp):
    """Retain the shared camera and room while replacing direct illumination and objects."""
    scene, _ = studio["Studio"]("metal")
    for obj in list(scene.objects):
        if obj.type == "LIGHT":
            # Remove the lamp data too. A retained name adds a numeric suffix to
            # the next exported rectangle marker and turns it into a spot on import.
            bpy.data.lights.remove(obj.data, do_unlink=True)
        elif geometry != "metal" and obj.name.startswith("Copper "):
            bpy.data.objects.remove(obj, do_unlink=True)
    if geometry == "steps":
        ceramic = material("Ivory", (0.64, 0.56, 0.43), 0.75)
        for row in range(3):
            for column in range(7):
                height = 0.28 + 0.25 * ((row + column * 2) % 5)
                box(f"Column {row} {column}", ((column - 3) * 0.63, height / 2, (1 - row) * 0.77),
                    (0.44, height, 0.46), ceramic)
    elif geometry == "objects":
        studio["Ball"]("Ceramic", -1.4, material("Red", (0.58, 0.06, 0.025), 0.48))
        box("Block", (0, 0.58, 0), (0.85, 1.16, 0.85), material("Steel", (0.46, 0.5, 0.53), 0.32, 1))
        bpy.context.object.rotation_euler.z = math.radians(24)
        bpy.ops.mesh.primitive_torus_add(major_radius=0.45, minor_radius=0.17, major_segments=64,
                                        minor_segments=32, location=studio["ToBlender"]((1.4, 0.62, 0)),
                                        rotation=(math.pi / 2, 0, 0.33))
        ring = bpy.context.object
        ring.data.materials.append(material("Brass", (0.86, 0.55, 0.18), 0.22, 1))
        for face in ring.data.polygons:
            face.use_smooth = True
    area = None
    if lamp == "area":
        area = light("AREA", "Reference rectangle 2x1", (2.9, 3.1, 1.1), 125, (0.72, 0.89, 1.0))
        area.data.shape, area.data.size, area.data.size_y = "RECTANGLE", 2, 1
    elif lamp == "sun":
        sun = light("SUN", "Grazing", (-4.2, 2.6, 1.1), 1.2, (1.0, 0.78, 0.56))
        sun.data.angle = 0.07
    elif lamp == "spot":
        spot = light("SPOT", "Stage", (1.0, 3.2, 1.8), 250, (0.32, 0.55, 1.0))
        spot.data.spot_size, spot.data.spot_blend = 1.3, 0.5
    elif lamp == "point":
        light("POINT", "Bulb", (-1.7, 2.1, 1.2), 84, (1.0, 0.6, 0.34))
    return scene, area


def Main():
    """Export each shot and render the two reference engines without moving the camera."""
    destination = Path(sys.argv[sys.argv.index("--") + 1]).resolve()
    cases = sys.argv[sys.argv.index("--") + 2:] or list(CASES)
    destination.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="nerion-sweep-") as scratch:
        for name in cases:
            geometry, lamp, world = CASES[name]
            scene, area = Shot(geometry, lamp)
            studio["Export"](scene, area, destination / f"{name}.glb")
            if world:
                Environment(scene, world, destination / f"{name}.hdr")
            for engine in ("eevee", "cycles"):
                if engine == "eevee":
                    room["ConfigureEevee"](scene)
                else:
                    scene.render.engine = "CYCLES"
                    scene.cycles.samples = 96
                    scene.cycles.use_denoising = True
                    scene.cycles.max_bounces = 12
                scene.render.image_settings.file_format = "OPEN_EXR"
                scene.render.filepath = str(Path(scratch) / f"{name}-{engine}.exr")
                bpy.ops.render.render(write_still=True)
                image = bpy.data.images.load(scene.render.filepath)
                room["WriteDisplayImage"](image, destination / f"{name}-{engine}.png")
                bpy.data.images.remove(image)


if __name__ == "__main__":
    Main()
