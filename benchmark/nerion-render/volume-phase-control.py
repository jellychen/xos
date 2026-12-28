"""Check the three-closure Blender volume references against a two-node coefficient form."""

import json
from pathlib import Path
import runpy
import sys

import bpy
import numpy as np


def reduce_volume(material, graph):
    """Preserve both angular laws while folding the absorbing leaf into the first coefficient."""
    root = graph[graph[-1]["links"]["volume"][0]]
    mix = graph[root["links"]["first"][0]]
    absorber = graph[root["links"]["second"][0]]
    if (root["type"] not in {"mixSurface", "addSurface"} or mix["type"] != "mixSurface"
            or absorber["type"] != "volumeAbsorption"):
        raise ValueError("Expected the nested phase audit mixture")
    if root["type"] == "mixSurface":
        absorption_scale = np.float32(root["inputs"]["factor"])
        scatter_scale = np.float32(1) - absorption_scale
    else:
        absorption_scale = scatter_scale = np.float32(1)
    tint = np.asarray(absorber["inputs"]["color"][:3], "f")
    absorption = (1 - tint) * (absorption_scale * np.float32(absorber["inputs"]["density"]))
    weight = np.float32(mix["inputs"]["factor"])
    tree = material.node_tree
    tree.nodes.clear()
    output = tree.nodes.new("ShaderNodeOutputMaterial")
    add = tree.nodes.new("ShaderNodeAddShader")
    for index, (socket, factor) in enumerate((("first", np.float32(1) - weight), ("second", weight))):
        leaf = graph[mix["links"][socket][0]]
        values = leaf["inputs"]
        node = tree.nodes.new("ShaderNodeVolumeCoefficients")
        node.phase = leaf["properties"]["phase"]
        if node.phase == "DRAINE":
            node.inputs["Anisotropy"].default_value = values["anisotropy"]
            node.inputs["Alpha"].default_value = values["alpha"]
        elif node.phase == "MIE":
            node.inputs["Diameter"].default_value = values["diameter"]
        else:
            raise ValueError("Unexpected phase in the mixed column")
        coefficient = np.asarray(values["color"][:3], "f")
        coefficient *= scatter_scale * factor * np.float32(values["density"])
        node.inputs["Scatter Coefficients"].default_value = coefficient
        node.inputs["Absorption Coefficients"].default_value = absorption if index == 0 else (0, 0, 0)
        node.inputs["Emission Coefficients"].default_value = (0, 0, 0)
        tree.links.new(node.outputs["Volume"], add.inputs[index])
    tree.links.new(add.outputs[0], output.inputs["Volume"])


def check(root, backend):
    """Render the same packet after reformulating only the two three-closure materials."""
    host = runpy.run_path(str(Path(__file__).parent / "reference/render.py"))
    packet = json.loads((root / "scene.json").read_bytes())
    bpy.ops.wm.read_factory_settings(use_empty=True)
    scene = bpy.context.scene
    device = host["configure"](scene, packet, backend)
    host["camera"](scene, packet)
    for light in packet["lights"]:
        host["light"](scene, light)
    with (root / "scene.bin").open("rb") as stream:
        host["geometry"](scene, packet, stream)
    meshes = [obj for obj in scene.objects if obj.type == "MESH"]
    if len(meshes) != 18 or len(packet["graphs"]) != 18:
        raise ValueError("Expected the phase audit grid")
    for index in (11, 17):
        if packet["materials"][index]["graph"] != index:
            raise ValueError("Unexpected material order")
        reduce_volume(meshes[index].active_material, packet["graphs"][index])
    host["capture"](scene, packet, root / "coefficients")
    original = np.fromfile(root / "frame.bin", "<f4")
    control = np.fromfile(root / "coefficients.bin", "<f4")
    if (control.size != np.prod(packet["size"]) * 4 or control.shape != original.shape
            or not np.isfinite(control).all() or not np.isfinite(original).all()):
        raise ValueError("Invalid paired control frames")
    difference = np.abs(original - control).reshape(-1, 4)
    stats = dict(blender=bpy.app.version_string, device=device, size=packet["size"],
                 samples=packet["samples"], rgbMAE=float(difference[:, :3].mean()),
                 maximum=float(difference.max()), changedPixels=int(difference.any(axis=1).sum()))
    (root / "coefficients.json").write_text(json.dumps(stats, indent=2), encoding="utf-8")
    print(root.name, stats)
    if stats["rgbMAE"] > 1e-5 or difference[:, 3].max() > 1e-6:
        raise ValueError("Inconsistent three-closure and two-coefficient volume references")


if __name__ == "__main__":
    kind, *folders = sys.argv[sys.argv.index("--") + 1:]
    for folder in folders:
        check(Path(folder), kind)
