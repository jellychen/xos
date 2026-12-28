"""Render every exposed output with Cycles and compare unfiltered scene-linear RGBA."""

import json
from pathlib import Path
import runpy
import shutil
import tempfile
import sys

import bpy
import numpy as np


MAXIMUM = 1e-4


def render_backgrounds(root, cases, size, reference):
    """Render the same world-only sky tiles as the native cameras without mesh geometry."""
    scene = bpy.context.scene
    for obj in list(scene.objects):
        if obj != scene.camera:
            scene.collection.objects.unlink(obj)
    scene.render.film_transparent = False
    scene.render.resolution_x = scene.render.resolution_y = size
    tree = scene.world.node_tree
    tree.nodes.clear()
    surface = tree.nodes.new("ShaderNodeBackground")
    output = tree.nodes.new("ShaderNodeOutputWorld")
    second = tree.nodes.new("ShaderNodeBackground")
    blend = tree.nodes.new("ShaderNodeMixShader")
    added = tree.nodes.new("ShaderNodeAddShader")
    split = tree.nodes.new("ShaderNodeMixShader")
    camera = tree.nodes.new("ShaderNodeLightPath")
    tree.links.new(surface.outputs[0], blend.inputs[1])
    tree.links.new(second.outputs[0], blend.inputs[2])
    tree.links.new(surface.outputs[0], added.inputs[0])
    tree.links.new(blend.outputs[0], added.inputs[1])
    tree.links.new(camera.outputs["Is Camera Ray"], split.inputs[0])
    tree.links.new(second.outputs[0], split.inputs[1])
    tree.links.new(added.outputs[0], split.inputs[2])
    for index, tile in enumerate(cases):
        if tile["node"] not in {"background", "outputWorld"}:
            continue
        surface.inputs["Color"].default_value = (*tile["point"], 1.0)
        surface.inputs["Strength"].default_value = tile["strength"]
        shader = surface
        if tile["node"] == "outputWorld":
            r, g, b = tile["point"]
            second.inputs["Color"].default_value = (b, r, g, 1.0)
            second.inputs["Strength"].default_value = 0.625
            blend.inputs[0].default_value = g
            shader = {"": blend, "sharedAdd": added, "camera": split}[tile["variant"]]
        tree.links.new(shader.outputs[0], output.inputs["Surface"])
        scene.render.filepath = str(root / f"world-{index}.exr")
        if "FINISHED" not in bpy.ops.render.render(write_still=True):
            raise RuntimeError("Incomplete world render")
        frame = bpy.data.images.load(scene.render.filepath, check_existing=False)
        pixels = np.empty(size * size * 4, "f")
        frame.pixels.foreach_get(pixels)
        x, y = tile["x"], tile["y"]
        reference[y:y+size, x:x+size] = pixels.reshape(size, size, 4)[::-1]
        bpy.data.images.remove(frame)


def encode_target(image, encoding):
    """Convert scene-linear RGB to the target presentation space, leaving alpha linear."""
    if encoding == "linear":
        return image
    if encoding != "sRGB":
        raise ValueError(f"Unknown target encoding {encoding}")
    result = image.copy()
    rgb = np.maximum(image[..., :3], 0)
    result[..., :3] = np.where(rgb <= 0.0031308, 12.92 * rgb, 1.055 * np.power(rgb, 1 / 2.4) - 0.055)
    return result


def compare_photometry(root, host, cases, size, native, encoding):
    """Re-render the original photometry with Cycles, leaving the EEVEE audit untouched."""
    with tempfile.TemporaryDirectory() as folder:
        directory = Path(folder)
        for name in ("scene.json", "scene.bin", "audit.json"):
            shutil.copyfile(root / name, directory / name)
        host["render"](directory, "CPU")
        reference = np.fromfile(directory / "frame.bin", "<f4").reshape(native.shape)
    selected = [tile for tile in cases if tile["node"] == "iesTexture"]
    if not selected:
        raise ValueError("Missing photometry probes")
    for tile in selected:
        x, y = tile["x"], tile["y"]
        patch = np.s_[y+1:y+size-1, x+1:x+size-1]
        a, b = native[patch], reference[patch].astype(np.float64)
        if not np.isfinite(b).all() or b.min() < 0 or b.max() > 1:
            raise ValueError("IES reference exceeds linear RGBA8 range")
        error = np.abs(np.rint(a * 255) - np.rint(encode_target(b, encoding) * 255))
        tile["cyclesCodeError"] = int(error.max())
        tile["cyclesLinear"] = b.mean((0, 1)).tolist()
    passed = sum(t["cyclesCodeError"] == 0 for t in selected)
    maximum = max(t["cyclesCodeError"] for t in selected)
    print(f"IES against Cycles RGBA8 {passed}/{len(selected)}, maximum code error {maximum}", flush=True)
    return dict(passed=passed, tested=len(selected), maximum=maximum)


def audit(root, backend="CPU"):
    """Use an explicit error budget per pixel. Never average failures into passing results."""
    module = Path(__file__).resolve().parent
    host = runpy.run_path(str(module / "reference/render.py"))
    if backend not in ("CPU", "EEVEE"):
        raise ValueError(f"Unexpected reference backend {backend}")
    host["render"](root, backend)
    engine = "Cycles" if backend == "CPU" else "EEVEE"
    metadata = json.loads((root / "audit.json").read_text(encoding="utf-8"))
    scene = json.loads((root / "scene.json").read_text(encoding="utf-8"))
    catalog = json.loads((module.parents[1] / "components/nerion-render/shader/node-catalog.json")
                         .read_text(encoding="utf-8"))
    # The native flat grid excludes interiors and ray exits. Their dedicated
    # volume and portal fixtures supply closed meshes and visible exit targets.
    catalog = {key: record for key, record in catalog.items()
               if "volume" not in record["outputs"].values() and key != "rayPortal"}
    width, height = scene["size"]
    images = [np.fromfile(root / name, "<f4").reshape(height, width, 4).astype(np.float64)
              for name in ("native.bin", "frame.bin")]
    expected = {(name, output) for name, schema in catalog.items()
                for output in (schema["outputs"] or ["surface"])}
    if width <= 0 or height <= 0:
        raise ValueError("Empty audit framebuffer")
    sampled = {}
    occupied = set()
    tested = set()
    failed = set()
    size = metadata["tileSize"]
    if size < 3:
        raise ValueError("Audit tiles have no interior pixels")
    cases = metadata["tiles"]
    render_backgrounds(root, cases, size, images[1])
    images[1].astype("<f4").tofile(root / "frame.bin")
    encoding = metadata.get("encoding", "linear")
    if encoding != "linear" and backend != "EEVEE":
        raise ValueError("Presentation encoding requires an EEVEE reference")
    images[1] = encode_target(images[1], encoding)
    for test in cases:
        key = test["node"], test["socket"]
        tested.add(key)
        # Retain every interior pixel, excluding the single-pixel shared geometry border.
        x, y = test["x"], test["y"]
        if ((x, y) in occupied or x % size or y % size or min(x, y) < 0
                or x + size > width or y + size > height):
            raise ValueError(f"Overlapping or invalid tile for {key}")
        occupied.add((x, y))
        group = (*key, test.get("variant", ""))
        sampled.setdefault(group, set()).add(tuple(test["point"]))
        # World frames have no geometric border. Compare every rendered pixel.
        inset = 0 if key[0] in ("outputWorld", "wireframe") else 1
        extent = size - 2 * inset
        a, b = [image[y + inset:y + size - inset, x + inset:x + size - inset] for image in images]
        if a.shape != (extent, extent, 4) or not np.isfinite([a, b]).all():
            raise ValueError(f"Invalid trace data for {key}")
        test["rawMaximum"] = float(np.max(np.abs(a - b)))
        if key[0] == "skyTexture":
            # Compare the captured emission in the same range as the other
            # probes. A clipped target could hide a mismatch in solar radiance.
            if test["skyType"] != "PREETHAM" or not np.isclose(np.linalg.norm(test["sunDirection"]), 1):
                raise ValueError(f"Invalid sky model or sun direction for {group}")
            if any(np.any((rgb <= 0) | (rgb >= 1)) for rgb in (a[..., :3], b[..., :3])):
                raise ValueError(f"Clipped sky probe {group} at {test['point']}")
            if encoding == "linear":
                test["radianceMaximum"] = float(np.max(np.abs(a[..., :3] - b[..., :3])) / test["strength"])
        if backend == "EEVEE":
            # Match the UNORM output format. One code point of error still fails.
            a, b = (np.rint(np.clip(image, 0, 1) * 255) / 255 for image in (a, b))
        if key[0] == "noise" and test.get("variant"):
            a, b = a.copy(), b.copy()
            for image in (a, b):
                rgb = image[:, :, :3]
                if np.any((rgb <= 0) | (rgb >= 1)):
                    raise ValueError(f"Clipped noise probe {group}")
                rgb[:] = (rgb - 0.5) * 8
        if key[0] in ("mapping", "vectorRotate", "vectorTransform", "displacement", "vectorDisplacement", "tangent"):
            a, b = a.copy(), b.copy()
            for image in (a, b):
                image[:, :, :3] = (image[:, :, :3] - 0.5) * 4
        if key[0] == "radialTiling" and key[1] in {"id", "rotation"}:
            a, b = a.copy(), b.copy()
            for image in (a, b):
                image[:, :, :3] *= 8
        error = np.abs(a - b)
        j, i, channel = np.unravel_index(error.argmax(), error.shape)
        # Keep coordinates in the original top-down image so discontinuities can be reproduced.
        test.update(maximum=float(error.max()), mae=float(error.mean()),
                    worstPixel=[x+inset+int(i), y+inset+int(j)],
                    failedPixels=int(np.count_nonzero(error.max(axis=2) > MAXIMUM)),
                    testedPixels=int(error.shape[0] * error.shape[1]),
                    rmse=float(np.sqrt(np.mean(error**2))), channel="RGBA"[channel],
                    native=a[j, i].tolist(), reference=b[j, i].tolist())
        test["passed"] = test["maximum"] <= MAXIMUM
        if not test["passed"]:
            failed.add(key)
    groups = {(node, socket, "") for node, socket in expected}
    groups.update(("outputWorld", "surface", kind) for kind in ("sharedAdd", "camera"))
    groups.update(("iesTexture", "factor", kind) for kind in
                  ("A", "A_SYMMETRIC", "B", "B_SYMMETRIC", "C_QUADRANT", "C_HALF",
                   "C_ROTATED", "C_SEAM", "C_CUTOFF", "C_AXIAL"))
    filters = catalog["environmentTexture"]["properties"]
    groups.update(("environmentTexture", "color", projection + "." + interpolation)
                  for projection in filters["projection"] for interpolation in filters["interpolation"])
    groups.update(("skyTexture", "color", "PREETHAM." + variant) for variant in ("OBLIQUE", "HAZE"))
    modes = catalog["noise"]["properties"]
    groups.update(("noise", output, dimension + "." + kind)
                  for output in catalog["noise"]["outputs"] for dimension in modes["dimensions"]
                  for kind in (*modes["fractal"], "FBM_SIGNED"))
    if set(sampled) != groups or any(len(points) != 3 for points in sampled.values()) or len(cases) != 3 * len(groups):
        raise ValueError("Every output must have three distinct probes")
    if tested != expected:
        raise ValueError(f"Catalog mismatch {tested ^ expected}")
    for name, socket in sorted(failed):
        worst = max((t for t in cases if t["node"] == name and t["socket"] == socket),
                    key=lambda t: t["maximum"])
        print(f"FAIL {name}.{socket} max {worst['maximum']:.7g} "
              f"native {np.round(worst['native'], 5)} {engine} {np.round(worst['reference'], 5)}")
    if backend == "EEVEE":
        metadata["photometry"] = compare_photometry(root, host, cases, size, images[0], encoding)
    successful = sum(t["passed"] for t in cases)
    summary = (f"{engine} {bpy.app.version_string} RGBA max <= {MAXIMUM}, "
               f"{len(catalog) - len(set(k[0] for k in failed))}/{len(catalog)} node types, "
               f"{len(tested - failed)}/{len(tested)} outputs, {successful}/{len(cases)} samples")
    print(summary, flush=True)
    metadata.update(engine=engine, summary=summary, threshold=MAXIMUM, version=bpy.app.version_string,
                    samples=scene["samples"], bounces=scene["bounces"])
    (root / "results.json").write_text(json.dumps(metadata, indent=2), encoding="utf-8")
    if failed or metadata.get("photometry", {}).get("maximum", 0):
        raise RuntimeError(f"{len(failed)} shader outputs differ from the reference")


if __name__ == "__main__":
    folder, *options = sys.argv[sys.argv.index("--") + 1:]
    audit(Path(folder), *options)
