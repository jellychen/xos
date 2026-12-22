"""Build and run native checks in the workspace managed by benchmark/run-clean.py."""

import argparse
import json
import math
import os
from pathlib import Path
import re
import statistics
import subprocess
import sys


HERE = Path(__file__).resolve().parent


def build(root, target):
    """Find the exact executable in this run's build tree, independent of platform and mode."""
    subprocess.run(["xmake", "build", target], check=True)
    filename = target + (".exe" if os.name == "nt" else "")
    paths = [p for p in (root / "build").rglob(filename) if p.is_file()]
    if len(paths) != 1:
        raise RuntimeError(f"Expected a single {filename} in {root / 'build'}, found {paths}")
    return paths[0]


def capture_audit(command, output, failures):
    """Keep a failed native render distinct from a completed image comparison."""
    error = output / "capture-error.json"
    error.unlink(missing_ok=True)
    (output / "results.json").unlink(missing_ok=True)
    result = subprocess.run(command, stderr=subprocess.PIPE, text=True, errors="replace")
    if result.stderr:
        print(result.stderr, end="", file=sys.stderr)
    if result.returncode == 0:
        return True
    detail = result.stderr.strip() or f"Native renderer exited with status {result.returncode}"
    error.write_text(json.dumps(dict(status=result.returncode, message=detail)), encoding="utf-8")
    failures.append(f"{output.name} capture failed, {detail}")
    return False


def reference(executable, script, *args):
    """Run one test-only reference script with factory preferences and automatic scripts off."""
    subprocess.run([executable, "--background", "--factory-startup", "--disable-autoexec",
                    "--python-exit-code", "1", "--python", HERE / script, "--", *args], check=True)


def playback_result(output):
    """Extract a completed 720p edit run and reject malformed or inconsistent timings."""
    pattern = (r"^(\w+) 1280x720 three lobes, 60 edits and synchronous readbacks, "
               r"([0-9.eE+-]+) FPS, ([0-9.eE+-]+) ms/frame, "
               r"(\d+) new PSO, (\d+) prebuilt, 0 rebuilds$")
    match = re.search(pattern, output, re.MULTILINE)
    if not match:
        raise ValueError("Missing closure playback result")
    backend, fps, milliseconds, builds, prebuilt = match.groups()
    if float(fps) <= 0 or not math.isclose(float(fps) * float(milliseconds), 1000, rel_tol=1e-4):
        raise ValueError("Inconsistent closure playback rate")
    if "Forward baseline, 1 sample, linear RGBA8, no screen lighting or post effects" not in output:
        raise ValueError("Unidentified playback configuration")
    return dict(backend=backend, frames=60, forwardLinear=True,
                fps=float(fps), milliseconds=float(milliseconds),
                builds=int(builds), prebuilt=int(prebuilt), rebuilds=0)


def cache_result(backend, output):
    """Record completed cross-pool graph edits separately from the timed animation."""
    match = re.search(r"^Runtime graphs (\d+) layouts, (\d+) swaps, (\d+) new PSOs, "
                      r"identical-layout edits and restore (\d+) rebuilds$", output, re.MULTILINE)
    if not match:
        raise ValueError(f"Missing runtime graph results for {backend}")
    layouts, swaps, builds, rebuilds = map(int, match.groups())
    limit = {"metal": 2, "dawn": 0}.get(backend, 1)
    if layouts != 16 or swaps != 64 or builds > limit or rebuilds:
        raise ValueError(f"Invalid runtime graph results for {backend}")
    edits = re.search(r"^Metallic live graph, dormant input edits and (\d+) replays, (\d+) rebuilds$",
                      output, re.MULTILINE)
    if not edits or tuple(map(int, edits.groups())) != (8, 0):
        raise ValueError(f"Missing or invalid metallic graph replay for {backend}")
    groups = re.search(r"^Nested group graph, (\d+) replacements, (\d+) rebuilds$", output, re.MULTILINE)
    if not groups or tuple(map(int, groups.groups())) != (8, 0):
        raise ValueError(f"Invalid nested group replay for {backend}")
    refraction = re.search(r"^Refraction live graph, (\d+) edits and (\d+) pool swaps, (\d+) rebuilds$",
                           output, re.MULTILINE)
    if not refraction or tuple(map(int, refraction.groups())) != (8, 8, 0):
        raise ValueError(f"Invalid refraction graph replay for {backend}")
    tangent = re.search(r"^Metallic anisotropy and rotation, (\d+) edits, (\d+) rebuilds$", output, re.MULTILINE)
    if not tangent or tuple(map(int, tangent.groups())) != (8, 0):
        raise ValueError(f"Invalid metallic anisotropy replay for {backend}")
    named = re.search(r"^Named attributes, (\d+) edits and (\d+) pool swaps, (\d+) rebuilds$", output, re.MULTILINE)
    if not named or tuple(map(int, named.groups())) != (8, 8, 0):
        raise ValueError(f"Invalid named attribute replay for {backend}")
    flow = re.search(r"^Tangent live graph, (\d+) edits and (\d+) pool swaps, (\d+) rebuilds$",
                     output, re.MULTILINE)
    if not flow or tuple(map(int, flow.groups())) != (8, 8, 0):
        raise ValueError(f"Invalid UV tangent replay for {backend}")
    morph = re.search(r"^Tangent morph variants ([01]), (\d+) replays, (\d+) rebuilds$", output, re.MULTILINE)
    if not morph or tuple(map(int, morph.groups()[1:])) != (4, 0):
        raise ValueError(f"Invalid radial tangent morph replay for {backend}")
    vector = re.search(r"^Vector Displacement live graph, (\d+) edits and (\d+) pool swaps, (\d+) rebuilds$",
                       output, re.MULTILINE)
    winding = re.search(r"^Vector Displacement winding variants ([01])$", output, re.MULTILINE)
    if not winding or not vector or tuple(map(int, vector.groups())) != (8, 8, 0):
        raise ValueError(f"Invalid vector displacement replay for {backend}")
    displacement = re.search(r"^Displacement live graph, (\d+) edits and (\d+) pool swaps, (\d+) rebuilds$",
                             output, re.MULTILINE)
    if not displacement or tuple(map(int, displacement.groups())) != (8, 8, 0):
        raise ValueError(f"Invalid displacement replay for {backend}")
    transforms = re.search(r"^Vector Transform live graph, (\d+) edits, (\d+) rebuilds$",
                           output, re.MULTILINE)
    if not transforms or tuple(map(int, transforms.groups())) != (12, 0):
        raise ValueError(f"Invalid transform replay for {backend}")
    objects = re.search(r"^Object Info live graph, (\d+) edits, (\d+) pool swaps, (\d+) rebuilds$",
                        output, re.MULTILINE)
    if not objects or tuple(map(int, objects.groups())) != (12, 4, 0):
        raise ValueError(f"Invalid Object Info replay for {backend}")
    colors = re.search(r"^Vertex color live graph, (\d+) edits, (\d+) rebuilds$", output, re.MULTILINE)
    if not colors or tuple(map(int, colors.groups())) != (12, 0):
        raise ValueError(f"Invalid vertex color replay for {backend}")
    attributes = re.search(r"^Mesh attributes live graph, (\d+) edits, (\d+) rebuilds$", output, re.MULTILINE)
    if not attributes or tuple(map(int, attributes.groups())) != (8, 0):
        raise ValueError(f"Invalid mesh attribute replay for {backend}")
    geometry = re.search(r"^Geometry live graph, (\d+) edits, (\d+) rebuilds$", output, re.MULTILINE)
    if not geometry or tuple(map(int, geometry.groups())) != (12, 0):
        raise ValueError(f"Invalid geometry graph replay for {backend}")
    camera = re.search(r"^Camera Data live graph, (\d+) edits, (\d+) rebuilds$", output, re.MULTILINE)
    if not camera or tuple(map(int, camera.groups())) != (8, 0):
        raise ValueError(f"Invalid camera graph replay for {backend}")
    return dict(backend=backend, cameraEdits=int(camera[1]), cameraRebuilds=int(camera[2]), layouts=layouts, swaps=swaps, builds=builds, rebuilds=rebuilds,
                namedEdits=int(named[1]), namedSwaps=int(named[2]), namedRebuilds=int(named[3]),
                tangentEdits=int(flow[1]), tangentSwaps=int(flow[2]), tangentRebuilds=int(flow[3]),
                morphVariants=int(morph[1]), morphReplays=int(morph[2]), morphRebuilds=int(morph[3]),
                vectorDisplacementEdits=int(vector[1]), vectorDisplacementSwaps=int(vector[2]),
                vectorDisplacementRebuilds=int(vector[3]), windingVariants=int(winding[1]),
                displacementEdits=int(displacement[1]), displacementSwaps=int(displacement[2]),
                displacementRebuilds=int(displacement[3]),
                transformEdits=int(transforms[1]), transformRebuilds=int(transforms[2]),
                objectEdits=int(objects[1]), objectSwaps=int(objects[2]), objectRebuilds=int(objects[3]),
                colorEdits=int(colors[1]), colorRebuilds=int(colors[2]),
                attributeEdits=int(attributes[1]), attributeRebuilds=int(attributes[2]),
                geometryEdits=int(geometry[1]), geometryRebuilds=int(geometry[2]),
                refractionEdits=int(refraction[1]), refractionSwaps=int(refraction[2]),
                refractionRebuilds=int(refraction[3]),
                groupReplacements=int(groups[1]), groupRebuilds=int(groups[2]),
                anisotropyEdits=int(tangent[1]), anisotropyRebuilds=int(tangent[2]),
                metallicReplays=int(edits[1]), metallicRebuilds=int(edits[2]),
                capacity=None if backend == "dawn" else 2)


def playback_timing(backend, output, family="displacement"):
    """Validate the per-frame history before reporting a warmed playback rate."""
    label = {"displacement": "Displacement", "vector-displacement": "Vector Displacement",
             "tangent": "Tangent Displacement", "named-attribute": "Attribute Displacement",
             "world-output": "World Output", "wireframe": "Wireframe", "toon": "Toon"}[family]
    world = family == "world-output"
    header = re.search("^" + label + r" 1280x720 warmup 12 first ([0-9.eE+-]+) builds (\d+) rebuilds 0$",
                       output, re.MULTILINE)
    tag = {"world-output": "World", "wireframe": "Wire", "toon": "Toon"}.get(family, "Height")
    frames = re.findall("^" + tag + r" frame (\d+) ([0-9.eE+-]+) ([0-9.eE+-]+)$", output, re.MULTILINE)
    if not header or [int(f[0]) for f in frames] != list(range(120)):
        raise ValueError(f"Incomplete {family} playback for {backend}")
    times = [float(f[1]) for f in frames]
    edits = [float(f[2]) for f in frames]
    if not all(math.isfinite(t) and 0 < edit <= 1000 * t for t, edit in zip(times, edits)):
        raise ValueError(f"Invalid {family} timings for {backend}")
    return dict(driver=backend, worldOutput=world, wireframe=family == "wireframe", toon=family == "toon",
                displacement=not world and family not in ("wireframe", "toon"),
                vectorDisplacement=family == "vector-displacement",
                tangent=family == "tangent", namedAttribute=family == "named-attribute", frames=len(times), warmup=12,
                history=times, graphHistoryUs=edits, first=float(header[1]),
                forwardBuilds=int(header[2]), forwardRebuilds=0, fps=1000 / statistics.mean(times),
                median=statistics.median(times), p95=sorted(times)[113], max=max(times),
                missed=sum(t > 1000 / 60 for t in times), graphP95Us=sorted(edits)[113])


def shadow_timing(output):
    """Require all edit frames, one depth pass per move and a stable camera pipeline."""
    header = re.search(r"^WebGPU shadows 1280x720 warmup 12 first ([0-9.eE+-]+) depth 33 rebuilds 0$",
                       output, re.MULTILINE)
    frames = re.findall(r"^Shadow frame (\d+) ([0-9.eE+-]+)$", output, re.MULTILINE)
    if not header or [int(f[0]) for f in frames] != list(range(120)):
        raise ValueError("Incomplete WebGPU shadow playback")
    times = [float(f[1]) for f in frames]
    if not all(math.isfinite(t) and t > 0 for t in [float(header[1]), *times]):
        raise ValueError("Invalid WebGPU shadow frame duration")
    # The twelve warmup frames end at a movement boundary.
    return dict(first=float(header[1]), warmup=12, frames=120, history=times, depthPasses=30,
                forwardRebuilds=0, fps=1000 / statistics.mean(times), p95=sorted(times)[113],
                moved=statistics.mean(times[::4]),
                reused=statistics.mean(t for i, t in enumerate(times) if i % 4),
                missed=sum(t > 1000 / 60 for t in times))


def main():
    """Run requested checks, failing on the first invalid frame or comparison."""
    parser = argparse.ArgumentParser(description=__doc__)
    raster_devices = ["metal", "gles", "vulkan", "dx12"]
    trace_devices = ["webgpu", "metal-compute", "metal-rt", "vulkan-compute", "vulkan-rt",
                     "dx12-compute", "dx12-rt", "cuda"]
    animation = parser.add_mutually_exclusive_group()
    animation.add_argument("--falloff", action="store_true",
                           help="Animate emitter smoothing and tint over a fixed UV strength map")
    animation.add_argument("--ies", action="store_true",
                           help="Project LM-63 photometry onto the ground and animate its gain")
    animation.add_argument("--world", action="store_true",
                           help="Use one HDR panorama as a visible sky and as indirect lighting")
    animation.add_argument("--fractal", action="store_true",
                           help="Use multifractals and rebake a 4D ground texture every live frame")
    animation.add_argument("--cellular", action="store_true",
                           help="Use Voronoi textures and a rounded radial coordinate transform")
    animation.add_argument("--spectral", action="store_true",
                           help="Use Gabor-modulated thermal and wavelength materials for still or live benchmarks")
    animation.add_argument("--bump", action="store_true",
                           help="Use procedural spheres and a UV noise bump on the ground in still or live benchmarks")
    animation.add_argument("--angular", action="store_true",
                           help="Animate a Layer Weight tint in the live benchmark")
    animation.add_argument("--program", action="store_true",
                           help="Animate the compiled Fresnel and Layer Weight expression")
    forward_graph_devices = [*raster_devices, "dawn"]
    graph_devices = [*forward_graph_devices, "cpu", *trace_devices]
    parser.add_argument("--closure-playback", action="append", default=[], choices=forward_graph_devices,
                        help="Edit a layered graph for 60 frames and check PSO reuse and channel offsets")
    parser.add_argument("--closure-audit", action="append", default=[], choices=graph_devices,
                        help="Compare 64 mixed surfaces with Cycles or both EEVEE normal formats")
    parser.add_argument("--closure-convergence", action="store_true",
                        help="Repeat CPU closure and group references at three sample counts and four seeds")
    parser.add_argument("--toon-audit", action="append", default=[], choices=graph_devices,
                        help="compare diffuse and glossy Toon BSDFs against Blender")
    parser.add_argument("--refraction-audit", action="append", default=[], choices=graph_devices,
                        help="Compare transmission-only glass interfaces and dynamic material edits")
    parser.add_argument("--group-audit", action="append", default=[], choices=graph_devices,
                        help="Compare shared nested groups and republished instances with Blender")
    parser.add_argument("--world-output-audit", action="append", default=[], choices=["cpu", *trace_devices],
                        help="Compare direct and mirror views of a World Output against Cycles")
    parser.add_argument("--toon-live", action="append", default=[], choices=forward_graph_devices,
                        help="time Toon graph replacement and changes to mode, cone and color")
    parser.add_argument("--wireframe-live", action="append", default=[], choices=forward_graph_devices,
                        help="Animate wire widths, units and graph pools at 720p")
    parser.add_argument("--world-output-live", action="append", default=[], choices=forward_graph_devices,
                        help="Measure an animated camera sky and a separately lit plane for 120 frames")
    parser.add_argument("--displacement-live", action="append", default=[], choices=forward_graph_devices,
                        help="Time 120 full-screen 720p analytic UV displacement edits with readback")
    parser.add_argument("--vector-displacement-live", action="append", default=[], choices=forward_graph_devices,
                        help="Time 120 full-screen 720p tangent-space edits with RGB readback")
    parser.add_argument("--named-attribute-live", action="append", default=[], choices=forward_graph_devices,
                        help="Republish named mesh and object attributes each frame with 720p readback")
    parser.add_argument("--tangent-live", action="append", default=[], choices=forward_graph_devices,
                        help="Time 120 full-screen 720p UV tangent displacement edits with RGB readback")
    parser.add_argument("--wireframe-audit", action="append", default=[], choices=graph_devices,
                        help="Compare triangle edge widths in world and pixel units")
    parser.add_argument("--tangent-audit", action="append", default=[], choices=graph_devices,
                        help="Compare radial axes, UV names and tangent compositions on four poses")
    parser.add_argument("--vector-displacement-audit", action="append", default=[], choices=graph_devices,
                        help="Compare signed RGB offsets, tangent frames and mirrored UVs")
    parser.add_argument("--displacement-audit", action="append", default=[], choices=graph_devices,
                        help="Compare signed height vectors under nonuniform instance transforms")
    parser.add_argument("--transform-audit", action="append", default=[], choices=graph_devices,
                        help="Compare point, vector and normal conversions in three spaces")
    parser.add_argument("--named-attribute-audit", action="append", default=[], choices=graph_devices,
                        help="Compare geometry, object, instancer and view layer attributes with Blender")
    parser.add_argument("--object-audit", action="append", default=[], choices=graph_devices,
                        help="Compare per-object graph inputs and closure weights")
    parser.add_argument("--color-audit", action="append", default=[], choices=graph_devices,
                        help="Compare mesh color layers, interpolation, alpha and closure weights")
    parser.add_argument("--attribute-audit", action="append", default=[], choices=graph_devices,
                        help="Compare mesh attributes on folded panels with a split seam")
    parser.add_argument("--geometry-audit", action="append", default=[], choices=graph_devices,
                        help="Compare geometry inputs and closure weights against Cycles and EEVEE")
    parser.add_argument("--camera-audit", action="append", default=[], choices=graph_devices,
                        help="Compare runtime camera coordinates and distances against Cycles and EEVEE")
    parser.add_argument("--metallic-audit", action="append", default=[], choices=graph_devices,
                        help="Compare runtime F82 and physical conductor graphs with Cycles and EEVEE")
    parser.add_argument("--translucent-audit", action="append", default=[], choices=graph_devices,
                        help="Compare backlit diffuse transmission and mixed shader responses")
    parser.add_argument("--program-audit", action="append", default=[], choices=graph_devices,
                        help="Compare 512 program probes with Cycles or both EEVEE normal formats")
    parser.add_argument("--live", choices=raster_devices, action="append", default=[],
                        help="Time 120 animated frames including synchronous readback")
    parser.add_argument("--webgpu-shadow-live", action="store_true",
                        help="Measure a 720p Dawn graph with moving shadows and synchronous readback")
    parser.add_argument("--live-runs", type=int, default=1,
                        help="Repeat each live workload, alternating backend order and checking final pixels")
    parser.add_argument("--target-fps", type=float, default=60,
                        help="Minimum average FPS and reciprocal P95 frame time in live tests")
    parser.add_argument("--audit", nargs="?", const="cpu", action="append", default=[],
                        choices=["cpu-direct", *graph_devices], help="Require strict per-socket comparisons")
    parser.add_argument("--report", type=Path, help="Save an offline comparison report outside the build tree")
    parser.add_argument("--devices", action="store_true")
    parser.add_argument("--raster", choices=forward_graph_devices, action="append", default=[])
    parser.add_argument("--angle", type=Path)
    parser.add_argument("--blender", type=Path)
    parser.add_argument("--translator", type=Path, help="Optional local Cycles blender/shader.cpp to audit")
    parser.add_argument("--vulkan-reference", choices=["CPU", "CUDA", "METALRT", "METAL"],
                        default="METAL" if sys.platform == "darwin" else None,
                        help="Cycles device for Vulkan tracing comparisons (Metal on macOS)")
    parser.add_argument("--compare", choices=["CPU", "CUDA", "METALRT", "METAL", "EEVEE",
                                             "VULKAN", "VULKANRT", "EEVEE_VULKAN"],
                        action="append", default=[])
    parser.add_argument("--procedural", action="store_true", help="Use UV-dependent materials for comparisons")
    args = parser.parse_args()
    if "NXR_TEST_RUN_DIR" not in os.environ:
        parser.error("Run through python3 benchmark/run-clean.py")
    fixtures = {"closure": args.closure_audit, "group": args.group_audit}
    convergence = [family for family, targets in fixtures.items() if "cpu" in targets]
    if args.closure_convergence and not convergence:
        parser.error("--closure-convergence requires --closure-audit cpu or --group-audit cpu")
    if (args.compare or args.translator or args.audit or args.program_audit or
            args.closure_audit or args.translucent_audit or args.metallic_audit or
            args.world_output_audit or args.wireframe_audit or args.named_attribute_audit or args.camera_audit or args.tangent_audit or args.vector_displacement_audit or args.displacement_audit or args.transform_audit or args.object_audit or args.color_audit or args.attribute_audit or args.geometry_audit or args.group_audit or args.toon_audit or args.refraction_audit) and not args.blender:
        parser.error("Reference comparisons require --blender")
    if not args.vulkan_reference and any(item in ("VULKAN", "VULKANRT") for item in args.compare):
        parser.error("Choose the matching Cycles device using --vulkan-reference")
    if args.live_runs < 1 or (args.live_runs != 1 and not (args.live or args.webgpu_shadow_live)):
        parser.error("--live-runs needs a positive count and --live or --webgpu-shadow-live")
    if not math.isfinite(args.target_fps) or args.target_fps <= 0:
        parser.error("Target FPS must be positive")
    if args.falloff and not (args.live or args.compare):
        parser.error("--falloff requires --live or --compare")
    if args.ies and not (args.live or args.compare):
        parser.error("--ies requires --live or --compare")
    if args.world and not (args.live or args.compare):
        parser.error("--world requires --live or --compare")
    if args.fractal and not (args.live or args.compare):
        parser.error("--fractal requires --live or --compare")
    if args.cellular and not (args.live or args.compare):
        parser.error("--cellular requires --live or --compare")
    if args.spectral and not (args.live or args.compare):
        parser.error("--spectral requires --live or --compare")
    if args.bump and not (args.live or args.compare):
        parser.error("--bump requires --live or --compare")
    if args.program and set(args.live) != {"metal"}:
        parser.error("The compiled program timing workload requires --live metal")
    if args.angular and not args.live:
        parser.error("--angular requires a --live backend")
    if args.report and not (args.blender or args.live or args.webgpu_shadow_live or args.toon_live or args.wireframe_live or args.world_output_live or args.displacement_live or
                            args.vector_displacement_live or args.tangent_live or args.named_attribute_live or args.closure_playback or args.raster):
        parser.error("A report needs a reference, a live workload or raster tests")
    root = Path(os.environ["NXR_TEST_RUN_DIR"])
    failures = []
    tests = build(root, "nerion_render_tests")
    checks = [tests, "--texture-report", root / "textures.jsonl"]
    if args.devices:
        checks.append("--devices")
    if args.blender:
        inventory = [root / "inventory.json"]
        if args.translator:
            inventory.append(args.translator)
        reference(args.blender, "node-coverage.py", *inventory)
        checks.extend(["--cycles", args.blender, "--operator-report", root / "operators.json"])
    # Finish the requested device and frame comparisons after a numerical
    # mismatch. A failed invariant or a renderer error still stops the run.
    result = subprocess.run(checks, check=False)
    if result.returncode == 2:
        failures.append("Shader operator values differ from Cycles")
    else:
        result.check_returncode()
    caches = []
    for backend in dict.fromkeys(args.raster):
        args_for_backend = [tests, "--dawn"] if backend == "dawn" else [tests, "--raster", backend]
        if backend == "gles" and args.angle:
            args_for_backend.append(args.angle)
        result = subprocess.run(args_for_backend, stdout=subprocess.PIPE, text=True)
        print(result.stdout, end="")
        result.check_returncode()
        caches.append(cache_result(backend, result.stdout))
    if caches:
        (root / "realtime-cache.json").write_text(json.dumps(caches), encoding="utf-8")
    if args.webgpu_shadow_live:
        runs = []
        for iteration in range(1, args.live_runs + 1):
            result = subprocess.run([tests, "--webgpu-shadow-playback"], check=True,
                                    stdout=subprocess.PIPE, text=True)
            timing = shadow_timing(result.stdout)
            runs.append(timing)
            print(f"WebGPU shadows {timing['fps']:.1f} FPS, P95 {timing['p95']:.3f} ms")
            if timing["fps"] < args.target_fps or timing["p95"] > 1000 / args.target_fps:
                failures.append(f"WebGPU shadow run {iteration} missed the frame budget")
        (root / "webgpu-shadows.json").write_text(json.dumps(runs), encoding="utf-8")
    plays = [("displacement", name) for name in dict.fromkeys(args.displacement_live)]
    plays.extend(("vector-displacement", name) for name in dict.fromkeys(args.vector_displacement_live))
    plays.extend(("tangent", name) for name in dict.fromkeys(args.tangent_live))
    plays.extend(("named-attribute", name) for name in dict.fromkeys(args.named_attribute_live))
    plays.extend(("toon", name) for name in dict.fromkeys(args.toon_live))
    plays.extend(("wireframe", name) for name in dict.fromkeys(args.wireframe_live))
    plays.extend(("world-output", name) for name in dict.fromkeys(args.world_output_live))
    for family, backend in plays:
        command = [tests, f"--{family}-playback", backend]
        if backend == "gles" and args.angle:
            command.append(args.angle)
        result = subprocess.run(command, check=True, stdout=subprocess.PIPE, text=True)
        timing = playback_timing(backend, result.stdout, family)
        output = root / f"live-{family}-{backend}"
        output.mkdir(exist_ok=True)
        (output / "timing.json").write_text(json.dumps(timing), encoding="utf-8")
        print(f"{family} {backend} {timing['fps']:.1f} FPS, P95 {timing['p95']:.3f} ms")
        if timing["fps"] < args.target_fps or timing["p95"] > 1000 / args.target_fps:
            failures.append(f"{family} playback on {backend} missed the frame budget")
    timings = []
    for backend in dict.fromkeys(args.closure_playback):
        playback = [tests, "--webgpu-playback"] if backend == "dawn" else [
            tests, "--closure-playback", backend]
        if backend == "gles" and args.angle:
            playback.append(args.angle)
        result = subprocess.run(playback, stdout=subprocess.PIPE, text=True)
        print(result.stdout, end="")
        result.check_returncode()
        timings.append(playback_result(result.stdout))
    if timings:
        (root / "closure-playback.json").write_text(json.dumps(timings), encoding="utf-8")
    if args.compare or args.live:
        benchmark = build(root, "nerion_render_performance")
        for backend in args.compare:
            label = ("falloff" if args.falloff else "ies" if args.ies else "world" if args.world else "fractal" if args.fractal else "cellular" if args.cellular else "spectral" if args.spectral else "bump" if args.bump
                     else "procedural" if args.procedural else "uniform")
            output = root / f"reference-{label}-{backend}"
            output.mkdir(exist_ok=True)
            native = {"EEVEE": "RASTER", "EEVEE_VULKAN": "RASTER_VULKAN"}.get(backend, backend)
            host = {"VULKAN": args.vulkan_reference, "VULKANRT": args.vulkan_reference,
                    "EEVEE_VULKAN": "EEVEE"}.get(backend, backend)
            print(f"Measuring {label} scene on {native} against {host}", flush=True)
            variant = [] if label == "uniform" else [f"--{label}"]
            subprocess.run([benchmark, output, native, *variant], check=True)
            reference(args.blender, "compare.py", output, host)
        for iteration in range(1, args.live_runs + 1):
            order = args.live if iteration % 2 else reversed(args.live)
            for backend in order:
                first = root / f"live-{backend}"
                output = first if iteration == 1 else root / "repeat" / str(iteration) / backend
                output.mkdir(parents=True, exist_ok=True)
                workload = ("LIVE_FALLOFF" if args.falloff else "LIVE_IES" if args.ies else "LIVE_WORLD" if args.world else "LIVE_FRACTAL" if args.fractal else "LIVE_CELLULAR" if args.cellular
                            else "LIVE_SPECTRAL" if args.spectral else "LIVE_BUMP" if args.bump
                            else "LIVE_PROGRAM" if args.program else "LIVE_ANGULAR" if args.angular else "LIVE")
                command = [benchmark, output, workload, backend]
                if backend == "gles" and args.angle:
                    command.append(args.angle)
                subprocess.run(command, check=True)
                timing = json.loads((output / "timing.json").read_text(encoding="utf-8"))
                if timing["fps"] < args.target_fps or timing["p95"] > 1000 / args.target_fps:
                    failures.append(f"{backend} run {iteration} missed the {args.target_fps:g} FPS target")
                if iteration == 1 and args.blender:
                    reference(args.blender, "compare.py", output, "EEVEE")
                if iteration > 1 and (first / "native.bin").read_bytes() != (output / "native.bin").read_bytes():
                    failures.append(f"{backend} final image changed on run {iteration}")
    for backend in dict.fromkeys(args.world_output_audit):
        output = root / f"audit-world-output-{backend}"
        output.mkdir(exist_ok=True)
        if not capture_audit([tests, "--world-output-audit", output, backend], output, failures):
            continue
        try:
            reference(args.blender, "world-audit.py", output)
        except subprocess.CalledProcessError:
            results = output / "results.json"
            if not results.exists():
                raise
            failures.append(json.loads(results.read_text(encoding="utf-8"))["summary"])
    for backend in args.audit:
        trace = backend not in forward_graph_devices
        name = {"cpu": "CPU", "cpu-direct": "CPU-direct"}.get(backend, backend)
        output = root / f"audit-{name}"
        output.mkdir(exist_ok=True)
        command = [tests, "--audit-direct" if backend == "cpu-direct" else "--audit", output]
        if backend in trace_devices:
            command = [tests, "--audit-trace", output, backend]
        elif not trace:
            command.append(backend)
        if backend == "gles" and args.angle:
            command.append(args.angle)
        if not capture_audit(command, output, failures):
            continue
        results = output / "results.json"
        try:
            reference(args.blender, "audit.py", output, "CPU" if trace else "EEVEE")
        except subprocess.CalledProcessError:
            # Save all completed comparisons before failing the suite. A missing
            # result means the reference crashed, not a measured pixel mismatch.
            if not results.exists():
                raise
            failures.append(json.loads(results.read_text(encoding="utf-8"))["summary"])
    graph_runs = [("program", "--programs", name) for name in dict.fromkeys(args.program_audit)]
    graph_runs.extend(("closure", "--closure-audit", name) for name in dict.fromkeys(args.closure_audit))
    graph_runs.extend(("translucent", "--translucent-audit", name)
                      for name in dict.fromkeys(args.translucent_audit))
    graph_runs.extend(("toon-normal", "--toon-normal-audit", name) for name in dict.fromkeys(args.toon_audit))
    graph_runs.extend(("toon", "--toon-audit", name) for name in dict.fromkeys(args.toon_audit))
    graph_runs.extend(("toon-shadow", "--toon-shadow-audit", name)
                      for name in dict.fromkeys(args.toon_audit) if name in forward_graph_devices)
    graph_runs.extend(("refraction", "--refraction-audit", name)
                      for name in dict.fromkeys(args.refraction_audit))
    graph_runs.extend(("group", "--group-audit", name) for name in dict.fromkeys(args.group_audit))
    graph_runs.extend(("wire-perspective", "--wireframe-perspective", name)
                      for name in dict.fromkeys(args.wireframe_audit))
    graph_runs.extend(("wireframe", "--wireframe-audit", name)
                      for name in dict.fromkeys(args.wireframe_audit))
    graph_runs.extend(("tangent", "--tangent-audit", name)
                      for name in dict.fromkeys(args.tangent_audit))
    graph_runs.extend(("vector-displacement", "--vector-displacement-audit", name)
                      for name in dict.fromkeys(args.vector_displacement_audit))
    graph_runs.extend(("displacement", "--displacement-audit", name)
                      for name in dict.fromkeys(args.displacement_audit))
    graph_runs.extend(("transform", "--transform-audit", name)
                      for name in dict.fromkeys(args.transform_audit))
    graph_runs.extend(("named-attribute", "--named-attribute-audit", name)
                      for name in dict.fromkeys(args.named_attribute_audit))
    graph_runs.extend(("object", "--object-audit", name)
                      for name in dict.fromkeys(args.object_audit))
    graph_runs.extend(("color", "--color-audit", name)
                      for name in dict.fromkeys(args.color_audit))
    graph_runs.extend(("attribute", "--attribute-audit", name)
                      for name in dict.fromkeys(args.attribute_audit))
    graph_runs.extend(("geometry", "--geometry-audit", name)
                      for name in dict.fromkeys(args.geometry_audit))
    graph_runs.extend(("camera", "--camera-audit", name)
                      for name in dict.fromkeys(args.camera_audit))
    graph_runs.extend(("metallic", "--metallic-audit", name)
                      for name in dict.fromkeys(args.metallic_audit))
    for family, command, backend in graph_runs:
        hosts = ("EEVEE", "EEVEE_HQ") if backend in forward_graph_devices else ("CPU",)
        previous = None
        for host in hosts:
            name = backend + ("-hq" if host == "EEVEE_HQ" else "")
            output = root / f"audit-{family}-{name}"
            output.mkdir(exist_ok=True)
            if previous is None:
                capture = [tests, command, output, backend]
                if backend == "gles" and args.angle:
                    capture.append(args.angle)
                if len(hosts) > 1:
                    # The HQ comparison can only reuse this run's native frame.
                    (root / f"audit-{family}-{name}-hq" / "results.json").unlink(missing_ok=True)
                if not capture_audit(capture, output, failures):
                    break
                previous = output
            else:
                # Hold both the graph and native frame fixed while changing reference precision.
                for filename in ("scene.json", "scene.bin", "programs.json", "native.bin"):
                    (output / filename).write_bytes((previous / filename).read_bytes())
            results = output / "results.json"
            results.unlink(missing_ok=True)
            if family in convergence and backend == "cpu":
                (output / "closure-convergence.json").unlink(missing_ok=True)
            try:
                reference(args.blender, "program-audit.py", output, host)
            except subprocess.CalledProcessError:
                if not results.is_file():
                    raise
                failures.append(f"{family} {name} " + json.loads(results.read_text(encoding="utf-8"))["summary"])
    if args.closure_convergence:
        for family in convergence:
            folder = root / f"audit-{family}-cpu"
            if (folder / "results.json").exists():
                reference(args.blender, "closure-convergence.py", folder)
    if args.report:
        subprocess.run([sys.executable, HERE / "report.py", root, args.report], check=True)
    for message in failures:
        print("FAIL", message, file=sys.stderr)
    return int(bool(failures))


if __name__ == "__main__":
    sys.exit(main())
