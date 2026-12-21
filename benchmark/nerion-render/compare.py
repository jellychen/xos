"""Time warm Cycles renders or read an EEVEE reference inside Blender and compare linear RGB to the native median."""

import json
import runpy
import statistics
import sys
import time
from pathlib import Path

import bpy
import numpy as np


def compare_baked_ies(root, scene, host, packet, candidate):
    """Isolate EEVEE shading error using an independent Cycles bake of the IES factor."""
    surfaces = [(obj, obj.active_material.node_tree)
                for obj in scene.objects if obj.type == "MESH" and obj.active_material]
    profiles = [(obj, tree, node) for obj, tree in surfaces for node in tree.nodes
                if node.bl_idname == "ShaderNodeTexIES"]
    if len(profiles) != 1:
        raise ValueError("Expected one projected IES distribution")
    obj, tree, node = profiles[0]
    original = tree.get_output_node("ALL").inputs["Surface"]
    closure = original.links[0].from_socket
    consumers = [link.to_socket for link in node.outputs[0].links]
    # The original frame is complete. Only replace the unsupported IES
    # calculation, leaving its downstream color, gain and lighting intact.
    emission = tree.nodes.new("ShaderNodeEmission")
    tree.links.new(node.outputs[0], emission.inputs[0])
    tree.links.new(emission.outputs[0], original)
    texture = tree.nodes.new("ShaderNodeTexImage")
    texture.image = bpy.data.images.new("Cycles IES", 512, 512, float_buffer=True)
    texture.image.colorspace_settings.name = "Non-Color"
    texture.extension = "REPEAT"
    tree.nodes.active = texture
    bpy.ops.object.select_all(action="DESELECT")
    obj.select_set(True)
    bpy.context.view_layer.objects.active = obj
    scene.render.engine = "CYCLES"
    scene.cycles.device = "CPU"
    scene.cycles.samples = 1
    scene.cycles.use_denoising = False
    if "FINISHED" not in bpy.ops.object.bake(type="EMIT", margin=0, use_clear=True):
        raise RuntimeError("Cycles failed to bake the measured angular distribution")
    baked = np.empty(512 * 512 * 4, "f")
    texture.image.pixels.foreach_get(baked)
    peak = float(baked.reshape(-1, 4)[:, :3].max())
    if not np.isfinite(baked).all() or peak <= 1.0:
        raise ValueError("Missing HDR radiance in the Cycles IES bake")
    tree.links.new(closure, original)
    tree.nodes.remove(emission)
    for socket in consumers:
        tree.links.new(texture.outputs[0], socket)
    tree.nodes.remove(node)
    host["configure"](scene, packet, "EEVEE")
    host["capture"](scene, packet, root / "ies-baked")
    reference = np.fromfile(root / "ies-baked.bin", "<f4").reshape(-1, 4)[:, :3]
    delta = candidate - np.clip(reference, 0, 1)
    if not np.isfinite(delta).all() or reference.mean() < 0.01:
        raise ValueError("Invalid EEVEE result with baked photometry")
    return dict(mae=float(np.abs(delta).mean()), rmse=float(np.sqrt(np.mean(delta**2))),
                max=float(np.abs(delta).max()), peak=peak, resolution=512)


def compare(root, backend):
    """Exclude process startup, scene import and EXR I/O from Cycles timings."""
    module = Path(__file__).resolve().parent
    host = runpy.run_path(str(module / "reference/render.py"))
    host["render"](root, backend)
    scene = bpy.context.scene
    scene.render.use_persistent_data = True
    durations = []
    for iteration in range(0 if backend == "EEVEE" else 6):
        start = time.perf_counter()
        status = bpy.ops.render.render(write_still=False)
        elapsed = time.perf_counter() - start
        if "FINISHED" not in status:
            raise RuntimeError("Incomplete Cycles run")
        if iteration:
            durations.append(elapsed)

    packet = json.loads((root / "scene.json").read_text(encoding="utf-8"))
    device = (root / "device.txt").read_text(encoding="utf-8")
    size = np.prod(packet["size"])
    candidate, reference = (
        np.fromfile(root / name, "<f4").reshape(size, 4)[:, :3]
        for name in ("native.bin", "frame.bin")
    )
    if backend == "EEVEE":
        reference = np.clip(reference, 0, 1)
    delta = candidate - reference
    mae = np.mean(np.abs(delta))
    rmse = np.sqrt(np.mean(delta**2))
    if not np.isfinite(rmse) or min(candidate.mean(), reference.mean()) < 0.01:
        raise RuntimeError("Empty or nonfinite frame")
    stats = {"backend": backend, "version": bpy.app.version_string, "device": device.strip(),
             "size": packet["size"], "samples": packet["samples"], "bounces": packet["bounces"],
             "mae": float(mae), "rmse": float(rmse), "max": float(np.max(np.abs(delta)))}
    if backend == "EEVEE":
        if any(node["type"] == "iesTexture" for graph in packet["graphs"] for node in graph):
            stats["iesBaked"] = compare_baked_ies(root, scene, host, packet, candidate)
            print(f"EEVEE with Cycles IES bake MAE {stats['iesBaked']['mae']:.6f}")
        (root / "metrics.json").write_text(json.dumps(stats), encoding="utf-8")
        print(f"Comparison {device} {packet['size']} {packet['samples']} samples "
              f"clamped RGB MAE {mae:.6f} RMSE {rmse:.6f}, "
              f"means {candidate.mean():.6f}/{reference.mean():.6f}")
        return
    native = float((root / "native.txt").read_text(encoding="utf-8"))
    cycles = statistics.median(durations)
    stats.update(native=native, cycles=cycles, speedup=cycles / native, trials=durations)
    (root / "metrics.json").write_text(json.dumps(stats), encoding="utf-8")
    print(f"Comparison {device} {packet['size']} {packet['samples']} spp "
          f"{packet['bounces']} bounces, Cycles median {cycles:.6f}s "
          f"range {min(durations):.6f}-{max(durations):.6f}s, native {native:.6f}s, "
          f"speedup {cycles/native:.3f}x, linear RGB MAE {mae:.6f} RMSE {rmse:.6f}, "
          f"means {candidate.mean():.6f}/{reference.mean():.6f}")


if __name__ == "__main__":
    folder, kind = sys.argv[sys.argv.index("--") + 1:]
    compare(Path(folder), kind)
