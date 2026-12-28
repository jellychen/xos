"""Time warm Cycles renders or read an EEVEE reference inside Blender and compare linear RGB to the native median."""

import json
import runpy
import shutil
import statistics
import sys
import time
from pathlib import Path

import bpy
import numpy as np


def compare_quality(destination, samples, captures):
    """Measure both timed images against one independent higher-SPP Cycles render."""
    first = captures[0]
    packet = json.loads((first / "scene.json").read_bytes())
    device = json.loads((first / "metrics.json").read_bytes())["backend"]
    if (samples <= 24 or packet["samples"] != 16 or packet["denoise"]
            or device == "EEVEE"):
        raise ValueError("Use strictly more samples for a linear, undenoised path reference")
    for folder in captures:
        if any((first / name).read_bytes() != (folder / name).read_bytes()
               for name in ("scene.json", "scene.bin")):
            raise ValueError(f"Different geometry, materials or sampling settings in {folder}")
        extra = folder / "extra"
        extra_packet = json.loads((extra / "scene.json").read_bytes())
        if (extra_packet != dict(packet, samples=24)
                or (first / "scene.bin").read_bytes() != (extra / "scene.bin").read_bytes()):
            raise ValueError(f"Only sample count may change in {extra}")
    # An independent scramble prevents either 16-SPP estimate from sharing
    # a deterministic prefix of the higher-sample Cycles sequence.
    packet["samples"] = samples
    packet["seed"] = (packet["seed"] ^ 0x56A24C3D) & 0x7fffffff
    destination.mkdir(exist_ok=True)
    (destination / "scene.json").write_text(json.dumps(packet), encoding="utf-8")
    shutil.copyfile(first / "scene.bin", destination / "scene.bin")
    host = runpy.run_path(str(Path(__file__).with_name("reference") / "render.py"))
    host["render"](destination, device)
    size = int(np.prod(packet["size"]))

    def read(path):
        """Reject empty or invalid frames and preserve the original linear HDR range."""
        pixels = np.fromfile(path, "<f4").reshape(size, 4).astype(np.float64)
        if not np.isfinite(pixels).all() or pixels[:, :3].mean() <= 0:
            raise ValueError(f"Invalid path-tracing frame {path}")
        return pixels

    reference = read(destination / "frame.bin")

    def error(path):
        """Compute RGB and coverage differences separately without post-processing."""
        delta = read(path) - reference
        rgb = delta[:, :3]
        return dict(mae=float(np.abs(rgb).mean()), rmse=float(np.sqrt(np.mean(rgb**2))),
                    max=float(np.abs(rgb).max()), alphaMaximum=float(np.abs(delta[:, 3]).max()))

    for folder in captures:
        path = folder / "metrics.json"
        stats = json.loads(path.read_bytes())
        if (stats["backend"] == "EEVEE" or stats["bounces"] != packet["bounces"]
                or stats["size"] != packet["size"] or stats["version"] != bpy.app.version_string):
            raise ValueError(f"Unmatched path comparison at {path}")
        trials = json.loads((folder / "extra/native-trials.json").read_bytes())
        if (trials["paths"] != size * 24 or trials["device"] != stats["nativeMeasurements"]["device"]
                or trials["gpuIntegration"] != stats["nativeMeasurements"]["gpuIntegration"]
                or len(trials["trials"]) != 5 or statistics.median(trials["trials"]) != trials["median"]
                or any(not np.isfinite(t) or t <= 0 for t in trials["trials"])):
            raise ValueError(f"Invalid additional sampling run in {folder}")
        cycles = error(folder / "frame.bin")
        extra = error(folder / "extra/native.bin")
        meets = all(extra[key] <= cycles[key] for key in ("mae", "rmse", "alphaMaximum"))
        stats["quality"] = dict(samples=samples, seed=packet["seed"], backend=device,
                                native=error(folder / "native.bin"), cycles=cycles,
                                extra=extra, extraSamples=24, extraMeasurements=trials,
                                extraSpeedup=stats["cycles"] / trials["median"], meetsError=meets)
        path.write_text(json.dumps(stats), encoding="utf-8")
        print(folder.name, stats["quality"], flush=True)


def compare_lighting(destination, captures, volume=False):
    """Render a shared Cycles control for a fixed lighting or absorption scene."""
    first = captures[0]
    packet = json.loads((first / "scene.json").read_bytes())
    if packet["samples"] != 1 or packet["denoise"] or packet["size"] != [1280, 720]:
        raise ValueError("Expected a single-sample live scene")
    if volume and (packet["bounces"] not in (0, 2) or len(packet["materials"]) != 144
                   or not all("volume" in graph[-1]["links"] for graph in packet["graphs"])):
        raise ValueError("Expected 144 closed, absorbing boxes")
    common = ("scene.json", "scene.bin") if volume else ("scene.json", "scene.bin", "frame.bin")
    for folder in captures:
        if any((first / name).read_bytes() != (folder / name).read_bytes() for name in common):
            raise ValueError(f"Live scene or EEVEE target changed for {folder.name}")
    destination.mkdir(exist_ok=True)
    packet["samples"] = 128
    (destination / "scene.json").write_text(json.dumps(packet), encoding="utf-8")
    shutil.copyfile(first / "scene.bin", destination / "scene.bin")
    host = runpy.run_path(str(Path(__file__).with_name("reference") / "render.py"))
    host["render"](destination, "CPU")
    size = int(np.prod(packet["size"]))

    def read(path):
        pixels = np.fromfile(path, "<f4").reshape(size, 4)[:, :3]
        if not np.isfinite(pixels).all() or pixels.mean() < 0.01:
            raise ValueError(f"Empty lighting frame {path}")
        return np.clip(pixels, 0, 1)

    reference = read(destination / "frame.bin")
    single = None
    if volume and packet["bounces"] == 2:
        study = runpy.run_path(str(Path(__file__).with_name("volume-audit.py")))
        single = study["single_absorber"](destination, host)

    def difference(path):
        delta = read(path) - reference
        return dict(mae=float(np.abs(delta).mean()), rmse=float(np.sqrt(np.mean(delta**2))),
                    max=float(np.abs(delta).max()))

    for folder in captures:
        path = folder / "metrics.json"
        stats = json.loads(path.read_bytes())
        if stats["backend"] != "EEVEE" or (not volume and "screenControl" not in stats):
            raise ValueError("Missing paired EEVEE lighting measurements")
        source = "linear.bin" if stats.get("linearReadback") else "native.bin"
        control = dict(samples=packet["samples"], bounces=packet["bounces"],
                       version=bpy.app.version_string, eevee=difference(folder / "frame.bin"),
                       native=difference(folder / source))
        if volume:
            if single:
                control["singleAbsorber"] = single
            stats["cyclesVolume"] = control
        else:
            control["nativeOff"] = difference(folder / "screen-off.bin")
            stats["cyclesLighting"] = control
        print(folder.name, control, flush=True)
        path.write_text(json.dumps(stats), encoding="utf-8")


def screen_controls(root, scene, host, packet, candidate, reference):
    """Hold the final pose fixed and measure both screen-lighting switches independently."""
    if not scene.eevee.use_raytracing:
        raise ValueError("Expected an EEVEE reference with ray tracing enabled")
    scene.eevee.use_raytracing = False
    try:
        host["capture"](scene, packet, root / "ray-off")
    finally:
        scene.eevee.use_raytracing = True

    def read_rgb(name):
        rgb = np.fromfile(root / name, "<f4").reshape(len(candidate), 4)[:, :3]
        if not np.isfinite(rgb).all() or rgb.mean() < 0.01:
            raise ValueError(f"Invalid lighting control {name}")
        return rgb

    def difference(native, target):
        diff = native - target
        return dict(mae=float(np.abs(diff).mean()), rmse=float(np.sqrt(np.mean(diff**2))),
                    max=float(np.abs(diff).max()))

    direct = read_rgb("screen-off.bin")
    if direct.min() < 0 or direct.max() > 1:
        raise ValueError("Expected a linear RGBA8 readback")
    ray_off = np.clip(read_rgb("ray-off.bin"), 0, 1)
    return dict(nativeOff=difference(direct, reference),
                eeveeOff=difference(candidate, ray_off),
                bothOff=difference(direct, ray_off),
                nativeChanged=int(np.any(candidate != direct, axis=1).sum()),
                eeveeChanged=int(np.any(reference != ray_off, axis=1).sum()))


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


def compare_programs(root, shared):
    """Check both schedules on identical input packets, including the alpha channel."""
    folder = root / "independent"
    if any((folder / name).read_bytes() != (root / name).read_bytes()
           for name in ("scene.json", "scene.bin")):
        raise ValueError(f"Independent material inputs changed in {root}")
    control = json.loads((folder / "native-trials.json").read_bytes())
    trials = control["trials"]
    if (control.get("independentPrograms") is not True
            or shared.get("independentPrograms") is not False
            or any(control[key] != shared[key] for key in ("device", "gpuIntegration", "paths"))
            or len(trials) != 5 or any(not np.isfinite(t) or t <= 0 for t in trials)
            or statistics.median(trials) != control["median"]):
        raise ValueError(f"Unmatched path programs, device or timings in {root}")
    size = int(np.prod(json.loads((root / "scene.json").read_bytes())["size"]))
    original, linked = (np.fromfile(path / "native.bin", "<f4").reshape(size, 4)
                        for path in (folder, root))
    difference = np.abs(original - linked)
    if not np.isfinite(difference).all() or np.any(difference > 2.e-5 * np.maximum(1., np.abs(original))):
        raise ValueError(f"Shared path output changed in {root}, maximum {difference.max()}")
    return dict(measurements=control, speedup=control["median"] / shared["median"],
                changed=int(np.any(difference != 0, axis=1).sum()), maximum=float(difference.max()))


def compare(root, backend, control=False):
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
    # Dawn keeps the original display capture and performs a separate linear
    # readback of the restored frame outside the timed loop.
    programs = root / "programs.json"
    linear_readback = (backend == "EEVEE" and programs.is_file()
                       and json.loads(programs.read_bytes()).get("linearReadback", False))
    candidate, reference = (
        np.fromfile(root / name, "<f4").reshape(size, 4)[:, :3]
        for name in ("linear.bin" if linear_readback else "native.bin", "frame.bin")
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
        if linear_readback:
            stats["linearReadback"] = True
        timing = root / "timing.json"
        if timing.exists() and json.loads(timing.read_text(encoding="utf-8")).get("imageLitSpheres"):
            stats["screenControl"] = screen_controls(root, scene, host, packet, candidate, reference)
            print("Screen-lighting controls", stats["screenControl"])
        if any(node["type"] == "iesTexture" for graph in packet["graphs"] for node in graph):
            stats["iesBaked"] = compare_baked_ies(root, scene, host, packet, candidate)
            print(f"EEVEE with Cycles IES bake MAE {stats['iesBaked']['mae']:.6f}")
        (root / "metrics.json").write_text(json.dumps(stats), encoding="utf-8")
        print(f"Comparison {device} {packet['size']} {packet['samples']} samples "
              f"clamped RGB MAE {mae:.6f} RMSE {rmse:.6f}, "
              f"means {candidate.mean():.6f}/{reference.mean():.6f}")
        return
    native = float((root / "native.txt").read_text(encoding="utf-8"))
    measurements = root / "native-trials.json"
    if measurements.is_file():
        recorded = json.loads(measurements.read_bytes())
        trials = recorded["trials"]
        if (len(trials) != len(durations) or any(not np.isfinite(t) or t <= 0 for t in trials)
                or statistics.median(trials) != recorded["median"]
                or not np.isclose(native, recorded["median"], rtol=1e-5)
                or recorded["paths"] != int(size) * packet["samples"]
                or recorded["gpuIntegration"] != (backend != "CPU")):
            raise ValueError("Inconsistent native device, paths or timing samples")
        native = recorded["median"]
        stats["nativeMeasurements"] = recorded
    if control:
        stats["programControl"] = compare_programs(root, stats["nativeMeasurements"])
        print("Independent path programs", stats["programControl"], flush=True)
    cycles = statistics.median(durations)
    stats.update(native=native, cycles=cycles, speedup=cycles / native, trials=durations)
    (root / "metrics.json").write_text(json.dumps(stats), encoding="utf-8")
    print(f"Comparison {device} {packet['size']} {packet['samples']} spp "
          f"{packet['bounces']} bounces, Cycles median {cycles:.6f}s "
          f"range {min(durations):.6f}-{max(durations):.6f}s, native {native:.6f}s, "
          f"speedup {cycles/native:.3f}x, linear RGB MAE {mae:.6f} RMSE {rmse:.6f}, "
          f"means {candidate.mean():.6f}/{reference.mean():.6f}")


if __name__ == "__main__":
    folder, kind, *captures = sys.argv[sys.argv.index("--") + 1:]
    if kind == "QUALITY" and len(captures) >= 2:
        compare_quality(Path(folder), int(captures[0]), list(map(Path, captures[1:])))
    elif kind in ("LIGHTING", "VOLUME") and captures:
        compare_lighting(Path(folder), list(map(Path, captures)), volume=kind == "VOLUME")
    elif captures == ["CONTROL"] and kind in ("METALRT", "METAL", "CPU", "CUDA"):
        compare(Path(folder), kind, control=True)
    elif captures or kind in ("LIGHTING", "VOLUME"):
        raise ValueError("Unexpected lighting comparison arguments")
    else:
        compare(Path(folder), kind)
