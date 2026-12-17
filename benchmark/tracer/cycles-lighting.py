"""Time Cycles on the same lighting fixtures and camera used by --trace-lighting."""

import argparse
import json
from pathlib import Path
import runpy
import sys
import time

import bpy
import numpy as np


HERE = Path(__file__).resolve().parent
SWEEP = runpy.run_path(str(HERE.parent / "samples/desktop/lighting-sweep.py"))
SELECT = runpy.run_path(str(HERE / "cycles-replay.py"))["select_device"]


def MakeScene(name, source):
    """Recreate the authored Blender scene and bind the archived HDR without converting it."""
    if name in ("metal", "glass", "mixed"):
        return SWEEP["studio"]["Studio"](name)[0]
    geometry, lamp, world = SWEEP["CASES"][name]
    scene, _ = SWEEP["Shot"](geometry, lamp)
    if world:
        tree = scene.world.node_tree
        texture = tree.nodes.new("ShaderNodeTexEnvironment")
        texture.image = bpy.data.images.load(str(source / (name + ".hdr")))
        background = tree.nodes["Background"]
        tree.links.new(texture.outputs["Color"], background.inputs["Color"])
        background.inputs["Strength"].default_value = 1.0
    return scene


def Run(args, name):
    """Measure rendering to completion separately from the lossless scene-linear export."""
    scene = MakeScene(name, args.source)
    scene.render.engine = "CYCLES"
    scene.render.use_persistent_data = False
    devices = SELECT(scene, args.device)
    cycles = scene.cycles
    cycles.use_adaptive_sampling = False
    cycles.samples = args.spp
    cycles.max_bounces = 12
    cycles.diffuse_bounces = 12
    cycles.glossy_bounces = 12
    cycles.transmission_bounces = 12
    cycles.sample_clamp_indirect = 0
    cycles.blur_glossy = 0
    cycles.pixel_filter_type = "BOX"
    cycles.use_denoising = args.oidn
    if args.oidn:
        cycles.denoiser = "OPENIMAGEDENOISE"
        cycles.denoising_use_gpu = args.device != "CPU"
        cycles.denoising_quality = "HIGH"
        cycles.denoising_input_passes = "RGB_ALBEDO_NORMAL"
        cycles.denoising_prefilter = "FAST"

    destination = args.output / name
    scene.render.image_settings.file_format = "OPEN_EXR"
    scene.render.image_settings.color_depth = "32"
    scene.render.image_settings.color_mode = "RGBA"
    scene.render.filepath = str(destination.with_suffix(".exr"))
    timings = []
    for run in range(args.runs + 1):
        start = time.perf_counter_ns()
        status = bpy.ops.render.render(write_still=False)
        duration = (time.perf_counter_ns() - start) / 1e6
        if "FINISHED" not in status:
            raise RuntimeError(f"Render failed for {name}")
        timings.append(duration)
        print("TIME", name, run, duration, args.device, *devices, flush=True)

    if "FINISHED" not in bpy.ops.render.render(write_still=True):
        raise RuntimeError(f"Export failed for {name}")
    frame = bpy.data.images.load(scene.render.filepath, check_existing=False)
    if tuple(frame.size) != (640, 400):
        raise ValueError("Unexpected lighting camera resolution")
    data = np.empty(640 * 400 * 4, dtype=np.float32)
    frame.pixels.foreach_get(data)
    if not np.isfinite(data).all():
        raise ValueError("Nonfinite reference radiance")
    data.reshape(400, 640, 4)[::-1].tofile(destination.with_suffix(".rgba32f"))
    summary = dict(blender=bpy.app.version_string, device=args.device, devices=devices,
                   spp=args.spp, bounces=12, oidn=args.oidn, warmup_ms=timings[0],
                   render_ms=timings[1:])
    destination.with_suffix(".json").write_text(json.dumps(summary))
    print("OK", name, flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--spp", type=int, default=16)
    parser.add_argument("--runs", type=int, default=3)
    parser.add_argument("--oidn", action="store_true")
    parser.add_argument("--device", choices=["CPU", "METAL", "CUDA", "OPTIX", "HIP", "ONEAPI"],
                        required=True)
    options = parser.parse_args(sys.argv[sys.argv.index("--") + 1:])
    if not 1 <= options.spp <= 4096 or not 1 <= options.runs <= 100:
        parser.error("Invalid sample or trial count")
    options.output = options.output.resolve()
    options.source = options.source.resolve()
    options.output.mkdir(parents=True, exist_ok=True)
    for case in ("metal", "glass", "mixed", *SWEEP["CASES"]):
        Run(options, case)
