"""Audit both fields of a live World Output with independent Cycles mirror renders."""

import json
from pathlib import Path
import runpy
import sys

import bpy
import numpy as np


SIZE = 8
LIMIT = 0.0001


def capture_views(folder, states):
    """Reconstruct the graph from its controls, including the camera ray switch."""
    host = runpy.run_path(str(Path(__file__).parent / "reference" / "render.py"))
    bpy.ops.wm.read_factory_settings(use_empty=True)
    scene = bpy.context.scene
    packet = dict(size=[SIZE, SIZE], threads=2, samples=8, seed=0, bounces=1, glossy=0,
                  denoise=False, ortho=True, bounds=[-1, 1, -1, 1], near=0.25, far=20,
                  eye=[0, 0, 4], right=[1, 0, 0], up=[0, 1, 0], forward=[0, 0, -1])
    device = host["configure"](scene, packet, "CPU")
    host["camera"](scene, packet)
    scene.world = bpy.data.worlds.new("World")
    scene.world.use_nodes = True
    tree = scene.world.node_tree
    tree.nodes.clear()
    new, link = tree.nodes.new, tree.links.new
    warm, cool, visible = [new("ShaderNodeBackground") for _ in range(3)]
    warm.inputs["Color"].default_value = (1.5, 0.25, 0.125, 1)
    cool.inputs["Color"].default_value = (0.125, 0.5, 2.0, 1)
    blend, switch = new("ShaderNodeMixShader"), new("ShaderNodeMixShader")
    link(warm.outputs[0], blend.inputs[1])
    link(cool.outputs[0], blend.inputs[2])
    link(new("ShaderNodeLightPath").outputs["Is Camera Ray"], switch.inputs[0])
    link(blend.outputs[0], switch.inputs[1])
    link(visible.outputs[0], switch.inputs[2])
    link(switch.outputs[0], new("ShaderNodeOutputWorld").inputs["Surface"])

    # The mirror fully covers the orthographic camera at every sample.
    bpy.ops.mesh.primitive_plane_add(size=8)
    panel = bpy.context.object
    material = host["material"]()
    panel.data.materials.append(material)
    shader = material.node_tree
    mirror = shader.nodes.new("ShaderNodeBsdfAnisotropic")
    mirror.distribution = "GGX"
    mirror.inputs["Color"].default_value = (1, 1, 1, 1)
    mirror.inputs["Roughness"].default_value = 0
    output = shader.nodes.new("ShaderNodeOutputMaterial")
    shader.links.new(mirror.outputs[0], output.inputs["Surface"])
    views = []
    for state in states:
        visible.inputs["Color"].default_value = (*state["sky"], 1)
        blend.inputs[0].default_value = state["factor"]
        warm.inputs["Strength"].default_value = state["intensity"]
        cool.inputs["Strength"].default_value = state["intensity"]
        for reflected in (False, True):
            panel.hide_render = not reflected
            host["capture"](scene, packet, folder / "view")
            views.append(np.fromfile(folder / "view.bin", "<f4").reshape(SIZE, SIZE, 4))
    (folder / "device.txt").write_text(device, encoding="utf-8")
    return np.stack(views)


def audit(folder):
    """Compare every RGBA channel, preserving every failed pixel in the report."""
    states = json.loads((folder / "world.json").read_text(encoding="utf-8"))
    if (len(states) != 12 or len({tuple(t["sky"]) for t in states}) != 12 or
            len({t["factor"] for t in states}) != 12 or len({t["intensity"] for t in states}) != 5):
        raise ValueError("Twelve distinct camera and lighting states required")
    reference = capture_views(folder, states)
    reference.astype("<f4").tofile(folder / "frame.bin")
    native = np.fromfile(folder / "native.bin", "<f4").reshape(reference.shape)
    if not np.isfinite(native).all() or not np.isfinite(reference).all():
        raise ValueError("Nonfinite world frame")
    if any(np.array_equal(a, b) for a, b in zip(reference[::2], reference[1::2])):
        raise ValueError("Mirror reference did not exercise both world fields")
    tiles = []
    for i, (a, b) in enumerate(zip(native, reference)):
        delta = np.abs(a.astype(np.float64) - b.astype(np.float64))
        row, column, channel = map(int, np.unravel_index(delta.argmax(), delta.shape))
        maximum = float(delta.max())
        state = states[i // 2]
        tiles.append(dict(node="outputWorld", socket="reflection" if i % 2 else "camera",
                          point=state["sky"], variant=f"Mix {state['factor']:g} · IBL × {state['intensity']:g}", x=0, y=i * SIZE,
                          maximum=maximum, rawMaximum=maximum, mae=float(delta.mean()),
                          rmse=float(np.sqrt(np.mean(delta**2))), channel="RGBA"[channel],
                          worstPixel=[column, i * SIZE + row], testedPixels=SIZE * SIZE,
                          failedPixels=int(np.count_nonzero(delta.max(axis=2) > LIMIT)),
                          native=a[row, column].tolist(), reference=b[row, column].tolist(),
                          passed=maximum <= LIMIT))
    passed = sum(t["passed"] for t in tiles)
    summary = f"Cycles World Output {passed}/{len(tiles)} frames, RGBA max {max(t['maximum'] for t in tiles):.7g}"
    results = dict(tiles=tiles, tileSize=SIZE, threshold=LIMIT, engine="Cycles",
                   version=bpy.app.version_string, samples=8, bounces=1, summary=summary)
    (folder / "results.json").write_text(json.dumps(results, indent=2), encoding="utf-8")
    print(summary)
    if passed != len(tiles):
        raise RuntimeError(summary)


if __name__ == "__main__":
    audit(Path(sys.argv[sys.argv.index("--") + 1]))
