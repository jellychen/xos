"""Render the groom with native Cycles curves as a separate appearance reference."""

import argparse
import json
from pathlib import Path
import runpy
import sys

import bpy
import numpy as np


REFERENCE = runpy.run_path(str(Path(__file__).with_name("reference") / "render.py"))

# Direct reflectance in linear RGB, from chestnut to honey. These are hair
# colors, independent of the surface albedos on the triangulated comparison.
COLORS = ((0.125, 0.026, 0.009), (0.28, 0.076, 0.021),
          (0.47, 0.162, 0.043), (0.68, 0.325, 0.098))


def hair_material(color):
    """Build a Chiang hair closure with explicit longitudinal and radial widths."""
    material = REFERENCE["material"]()
    tree = material.node_tree
    hair = tree.nodes.new("ShaderNodeBsdfHairPrincipled")
    hair.model = "CHIANG"
    hair.parametrization = "COLOR"
    hair.inputs["Color"].default_value = (*color, 1.0)
    hair.inputs["Roughness"].default_value = 0.31
    hair.inputs["Radial Roughness"].default_value = 0.38
    hair.inputs["IOR"].default_value = 1.55
    output = tree.nodes.new("ShaderNodeOutputMaterial")
    tree.links.new(hair.outputs[0], output.inputs["Surface"])
    return material


def read_strands(path):
    """Read a fixed-size groom of shade indices and world-space XYZR control points."""
    with path.open("rb") as stream:
        count, length = map(int, np.fromfile(stream, "<u4", 2))
        if count < len(COLORS) or length < 2 or path.stat().st_size != 8 + count * (4 + 16 * length):
            raise ValueError("Invalid strand dimensions or truncated groom")
        record = np.dtype([("shade", "<u4"), ("points", "<f4", (length, 4))])
        strands = np.fromfile(stream, record, count)
    points = strands["points"]
    if set(strands["shade"]) != set(range(len(COLORS))):
        raise ValueError("Expected four populated hair shade classes")
    if not np.isfinite(points).all() or (points[:, :, 3] < 0).any() or (points[:, 0, 3] == 0).any():
        raise ValueError("Invalid strand position or radius")
    return strands


def add_strands(scene, root):
    """Pass the original world-space centerlines to Blender without a second basis change."""
    strands = read_strands(root / "strands.bin")
    scene.render.hair_type = "CYLINDER"
    scene.render.hair_subdiv = 2
    for shade, color in enumerate(COLORS):
        points = strands["points"][strands["shade"] == shade]
        count, length = points.shape[:2]
        groom = bpy.data.hair_curves.new(f"Hair {shade}")
        groom.add_curves([length] * count)
        groom.set_types(type="CATMULL_ROM")
        groom.attributes["position"].data.foreach_set("vector", points[:, :, :3].ravel())
        radii = groom.attributes.new("radius", "FLOAT", "POINT")
        radii.data.foreach_set("value", points[:, :, 3].ravel())
        groom.materials.append(hair_material(color))
        REFERENCE["attach"](scene, groom)
    return len(strands)


def render(root, samples):
    """Retain the packet's camera, illumination and substrate, replacing only the four fiber meshes."""
    packet = json.loads((root / "scene.json").read_bytes())
    packet["samples"] = samples
    packet["bounces"] = max(3, packet["bounces"])
    packet["denoise"] = False
    packet["threads"] = 0  # Honor Blender's -t argument.
    bpy.ops.wm.read_factory_settings(use_empty=True)
    scene = bpy.context.scene
    device = REFERENCE["configure"](scene, packet, "CPU")
    REFERENCE["camera"](scene, packet)
    for source in packet["lights"]:
        REFERENCE["light"](scene, source)
    with (root / "scene.bin").open("rb") as stream:
        REFERENCE["geometry"](scene, packet, stream)

    # The benchmark groups its tapered strands into four dense material
    # batches. A lower-resolution host sphere must remain in the scene.
    meshes = [obj for obj in scene.objects if obj.type == "MESH"]
    fibers = [obj for obj in meshes if len(obj.data.polygons) > 30000]
    if len(fibers) != len(COLORS) or len(meshes) != len(fibers) + 1:
        raise ValueError("Expected four fiber batches and one substrate")
    for obj in fibers:
        bpy.data.meshes.remove(obj.data, do_unlink=True)
    count = add_strands(scene, root)
    print(f"{device} with {count} native curves, {samples} samples, {packet['bounces']} bounces",
          flush=True)
    REFERENCE["capture"](scene, packet, root / "hair-curves")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path)
    parser.add_argument("samples", type=int, nargs="?", default=32)
    args = parser.parse_args(sys.argv[sys.argv.index("--") + 1:])
    if args.samples < 1:
        parser.error("The path sample count must be positive")
    render(args.folder.resolve(), args.samples)
