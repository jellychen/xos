"""Measure the signed Rec.709 color used by a unit-depth thermal volume in Blender."""
import json
from pathlib import Path
import runpy
import sys

import bpy
import numpy as np


def sample_grid(root):
    """Use independent cubes with no lights, scattering, or external field attributes."""
    bpy.ops.wm.read_factory_settings(use_empty=True)
    scene = bpy.context.scene
    scene.render.engine = "CYCLES"
    scene.cycles.use_denoising = False
    scene.cycles.use_adaptive_sampling = False
    scene.cycles.samples = 1
    scene.cycles.device = "CPU"
    scene.cycles.pixel_filter_type = "BOX"
    scene.cycles.max_bounces = 0
    scene.render.resolution_percentage = 100
    scene.render.resolution_x = 128
    scene.render.resolution_y = 32
    bpy.ops.object.camera_add(location=(0, 0, 4))
    scene.camera = bpy.context.object
    scene.camera.data.type = 'ORTHO'
    scene.camera.data.ortho_scale = 64
    bpy.ops.mesh.primitive_cube_add(size=1)
    base = bpy.context.object
    base.hide_render = True
    bounds = (800, 965, 1167, 1449, 1902, 3315, 6365, 12000)
    bands = [lo + (hi - lo) * (np.arange(32) + 0.5) / 32 for lo, hi in zip(bounds, bounds[1:])]
    bands.append([500, 799, 800, 860, 900, 964, 965, 980, 1000, 1100, 1166, 1167, 1400, 1448,
                  1449, 1500, 1750, 1901, 1902, 2000, 2250, 2750, 3314, 3315, 4000, 6364,
                  6365, 6500, 9700, 11999, 12000, 20000])
    temperatures = np.asarray(bands, dtype='f')
    for y, row in enumerate(temperatures):
        for x, temperature in enumerate(row):
            box = bpy.data.objects.new("Unit", base.data.copy())
            box.location = (2*x-31, 7-2*y, 0)
            scene.collection.objects.link(box)
            mat = bpy.data.materials.new("Thermal")
            mat.use_nodes = True
            box.data.materials.append(mat)
            tree = mat.node_tree
            tree.nodes.clear()
            out = tree.nodes.new("ShaderNodeOutputMaterial")
            node = tree.nodes.new("ShaderNodeVolumePrincipled")
            node.inputs["Density"].default_value = 0
            node.inputs["Blackbody Intensity"].default_value = 1
            node.inputs["Temperature"].default_value = float(temperature)
            tree.links.new(node.outputs["Volume"], out.inputs["Volume"])
    host = runpy.run_path(str(Path(__file__).parent / "reference/render.py"))
    root.mkdir(exist_ok=True)
    host["capture"](scene, {"size": [128, 32]}, root/"thermal")
    frame = np.fromfile(root/"thermal.bin", "<f4").reshape(32, 128, 4)
    pixels = frame.reshape(8, 4, 32, 4, 4)[:, 1:3, :, 1:3, :3].astype("d").mean(axis=(1, 3))
    reference = pixels / (5.670373e-14 / np.pi * temperatures.astype("d")[..., None]**4)
    if not np.isfinite(reference).all() or np.any(reference[..., 0] < 0.8):
        raise RuntimeError("Invalid thermal emission frame")
    return temperatures, reference


def fit(t, values):
    """Solve for three independent inverse-temperature and polynomial responses."""
    k = t.astype("d") * 0.001
    rg = np.linalg.lstsq(np.stack([1/k, np.ones_like(k), k], axis=1), values[:, :2], rcond=None)[0]
    b = np.polynomial.polynomial.polyfit(k, values[:, 2], 3)
    return np.concatenate([rg.T.ravel(), b])


def compare(root, temperatures, reference):
    """Compare compiled radiance directly and separately check ordinary clipped Blackbody."""
    capture = json.loads((root / "native.json").read_bytes())
    if not np.array_equal(capture["temperatures"], temperatures):
        raise ValueError("Thermal sample temperatures do not match")
    emission = np.asarray(capture["emission"], dtype="d")
    standalone = np.asarray(capture["blackbody"], dtype="d")
    for values in (standalone, emission):
        if values.shape != reference.shape or not np.isfinite(values).all():
            raise ValueError("Invalid thermal measurement")
    # Reconstruct the gain from positive channels only, without the last 32 probes.
    # Never use it to adjust the compiled volume emission under test.
    gains = []
    for channel in range(3):
        samples = standalone[:-1, :, channel]
        valid = samples > 0.01
        gains.append(float(np.median(reference[:-1, :, channel][valid] / samples[valid])))
    scale = 5.670373e-14 / np.pi * temperatures.astype("d")[..., None]**4
    error = np.abs(emission / scale - reference)
    clipped = np.abs(standalone * gains - np.maximum(reference, 0))
    report = dict(gains=gains, fitMaximum=float(error[:-1].max()),
                  probeMaximum=float(error[-1].max()), standaloneMaximum=float(clipped.max()))
    if (not np.isfinite(gains).all() or np.any(standalone < 0) or not np.any(emission < 0)
            or error.max() > 5e-6 or clipped.max() > 5e-6):
        raise AssertionError(f"Thermal signal mismatch {report}")
    return report


if __name__ == "__main__":
    folder = Path(sys.argv[-1])
    steps, colors = sample_grid(folder)
    fits = [fit(t, c).tolist() for t, c in zip(steps[:-1], colors[:-1])]
    result = dict(blender=bpy.app.version_string, temperatures=steps.tolist(),
                  samples=colors.tolist(), fits=fits, validation=compare(folder, steps, colors))
    (folder / "thermal.json").write_text(json.dumps(result, indent=2), encoding="utf-8")
    print("Signed thermal reference", result["validation"])
