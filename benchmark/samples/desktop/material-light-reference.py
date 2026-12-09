"""Export three shared GLBs and render their Eevee and Cycles references with one display transform."""

import math
from pathlib import Path
import runpy
import sys
import tempfile

import bpy
from mathutils import Vector


# Use the same linear-to-display transform as the indirect room and native ACES output.
room = runpy.run_path(str(Path(__file__).with_name("indirect-light-cycles.py")))
ToBlender = room["ToBlender"]
MakeMaterial = room["MakeMaterial"]
AddBox = room["AddBox"]


def Aim(obj, target):
    """Aim the camera or lamp's local negative Z at a Nerion world coordinate."""
    obj.rotation_euler = (Vector(ToBlender(target)) - obj.location).to_track_quat("-Z", "Y").to_euler()


def Light(kind, name, position, energy, color):
    """Create a normalized light and preserve its node transform during GLB export."""
    bpy.ops.object.light_add(type=kind, location=ToBlender(position))
    obj = bpy.context.object
    obj.name = obj.data.name = name
    obj.data.energy = energy
    obj.data.color = color
    Aim(obj, (0, 0.35, 0))
    if kind in ("POINT", "SPOT"):
        obj.data.shadow_soft_size = 0.01
    return obj


def Ball(name, x, material):
    """Place a shared tessellated sphere on the floor with smooth shading."""
    bpy.ops.mesh.primitive_uv_sphere_add(segments=64, ring_count=32, radius=0.58,
                                         location=ToBlender((x, 0.58, 0)))
    obj = bpy.context.object
    obj.name = name
    obj.data.materials.append(material)
    for face in obj.data.polygons:
        face.use_smooth = True


def Studio(stage):
    """Build exactly one shot, including the camera exported to the native renderer."""
    bpy.ops.wm.read_factory_settings(use_empty=True)
    scene = bpy.context.scene
    scene.world = bpy.data.worlds.new("Black environment")
    scene.world.use_nodes = True
    scene.world.node_tree.nodes.get("Background").inputs["Strength"].default_value = 0
    floor = MakeMaterial("Neutral floor", (0.32, 0.32, 0.32), 0.55)
    AddBox("Receiver", (0, -0.08, 0), (12, 0.16, 9), floor)
    AddBox("Back wall", (0, 1.45, -1.8), (12, 3, 0.1), floor)
    bpy.ops.object.camera_add(location=ToBlender((0, 2.0, 6.2)))
    scene.camera = bpy.context.object
    Aim(scene.camera, (0, 0.72, 0))
    scene.camera.data.lens = 47
    scene.camera.data.clip_start, scene.camera.data.clip_end = 0.1, 40
    scene.render.resolution_x, scene.render.resolution_y = 640, 400
    scene.render.resolution_percentage = 100
    area = None
    if stage == "metal":
        for x, roughness in zip((-1.4, 0, 1.4), (0.10, 0.30, 0.60)):
            material = MakeMaterial(f"Copper {roughness:.2f}", (0.95, 0.59, 0.32), roughness, 1)
            Ball(material.name, x, material)
        area = Light("AREA", "Reference rectangle 2x1", (-1.6, 3.4, 2.4), 85, (1, 0.85, 0.67))
        area.data.shape, area.data.size, area.data.size_y = "RECTANGLE", 2, 1
        Light("POINT", "Cool point", (2.6, 2, 1.6), 48, (0.4, 0.65, 1))
    elif stage == "glass":
        group = bpy.data.node_groups.new("glTF Material Output", "ShaderNodeTree")
        group.interface.new_socket(name="Thickness", in_out="INPUT", socket_type="NodeSocketFloat")
        for x, roughness in zip((-1.4, 0, 1.4), (0.02, 0.20, 0.45)):
            material = MakeMaterial(f"Glass {roughness:.2f}", (1, 1, 1), roughness)
            surface = material.node_tree.nodes.get("Principled BSDF")
            surface.inputs["Transmission Weight"].default_value = 1
            surface.inputs["IOR"].default_value = 1.5
            material.use_raytrace_refraction = True
            thickness = material.node_tree.nodes.new("ShaderNodeGroup")
            thickness.node_tree = group
            thickness.inputs["Thickness"].default_value = 1.16
            Ball(material.name, x, material)
        colors = [(0.02, 0.24, 0.34), (0.95, 0.70, 0.35)]
        stripes = [MakeMaterial(f"Stripe {i}", c, 0.82, emission=c) for i, c in enumerate(colors)]
        for i in range(25):
            AddBox(f"Stripe {i:02}", ((i - 12) * 0.25, 1.35, -1.70),
                   (0.25, 2.7, 0.05), stripes[i % 2])
        Light("POINT", "Glass highlight", (-2.2, 3.0, 1.8), 110, (1, 1, 1))
    else:
        sun = Light("SUN", "Low sun", (-2, 3.6, 2), 0.72, (1, 0.82, 0.6))
        sun.data.angle = 0.07
        spot = Light("SPOT", "Blue spot", (2.3, 2.4, 1.1), 180, (0.2, 0.55, 1))
        spot.data.spot_size, spot.data.spot_blend = 1.35, 0.4
        ceramic = MakeMaterial("Matte ceramic", (0.55, 0.55, 0.55), 0.75)
        for i, x in enumerate((-1.3, 0, 1.3)):
            height = (0.35, 0.65, 0.85)[i]
            AddBox(f"Caster {i}", (x, height + 0.18 * i, 0), (0.74, 2 * height, 0.72), ceramic)
    return scene, area


def Export(scene, area, path):
    """Encode camera, geometry and punctual lamps together, using radiometric scene units."""
    # glTF has no rectangular lamp. A marked spot carries its exact pose, color and power.
    # The native benchmark expands this marker back to a 2-by-1 one-sided rectangle.
    original = area.data if area else None
    if area:
        carrier = bpy.data.lights.new(original.name + " carrier", "SPOT")
        carrier.energy, carrier.color = original.energy, original.color
        area.data = carrier
    try:
        bpy.ops.export_scene.gltf(filepath=str(path), export_format="GLB", export_cameras=True,
                                  export_lights=True, export_animations=False,
                                  export_import_convert_lighting_mode="COMPAT")
    finally:
        if area:
            area.data = original


def Main():
    """Render each pair from the authored scene and publish the corresponding native input."""
    destination = Path(sys.argv[sys.argv.index("--") + 1]).resolve()
    destination.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="nerion-materials-") as scratch:
        for stage in ("metal", "glass", "mixed"):
            scene, area = Studio(stage)
            Export(scene, area, destination / f"{stage}.glb")
            for engine in ("eevee", "cycles"):
                if engine == "eevee":
                    room["ConfigureEevee"](scene)
                else:
                    scene.render.engine = "CYCLES"
                    scene.cycles.samples = 96
                    scene.cycles.use_denoising = True
                    scene.cycles.max_bounces = 12
                scene.render.image_settings.file_format = "OPEN_EXR"
                scene.render.filepath = str(Path(scratch) / f"{stage}-{engine}.exr")
                bpy.ops.render.render(write_still=True)
                image = bpy.data.images.load(scene.render.filepath)
                room["WriteDisplayImage"](image, destination / f"{stage}-{engine}.png")
                bpy.data.images.remove(image)


if __name__ == "__main__":
    Main()
