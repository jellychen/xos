"""Build and run native checks in the workspace managed by benchmark/run-clean.py."""

import argparse
import hashlib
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


def capture_audit(command, output, failures, *, timeout=None):
    """Keep a failed native render distinct from a completed image comparison."""
    error = output / "capture-error.json"
    error.unlink(missing_ok=True)
    (output / "results.json").unlink(missing_ok=True)
    try:
        result = subprocess.run(command, stderr=subprocess.PIPE, text=True, errors="replace",
                                timeout=timeout)
    except subprocess.TimeoutExpired:
        detail = f"{output.name} timed out after {timeout} seconds on {command[1]}"
        error.write_text(json.dumps(dict(timeout=timeout, message=detail)), encoding="utf-8")
        failures.append(detail)
        return False
    if result.stderr:
        print(result.stderr, end="", file=sys.stderr)
    if result.returncode == 0:
        return True
    detail = result.stderr.strip() or f"Native renderer exited with status {result.returncode}"
    error.write_text(json.dumps(dict(status=result.returncode, message=detail)), encoding="utf-8")
    failures.append(f"{output.name} capture failed, {detail}")
    return False


def reference(executable, script, *args, timeout=None):
    """Run one test-only reference script with factory preferences and automatic scripts off."""
    subprocess.run([executable, "--background", "--factory-startup", "--disable-autoexec",
                    "--python-exit-code", "1", "--python", HERE / script, "--", *args],
                   check=True, timeout=timeout)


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
    index = re.search(r"^Refraction IOR, (\d+) program edits, (\d+) rebuilds$", output, re.MULTILINE)
    if not index or tuple(map(int, index.groups())) != (8, 0):
        raise ValueError(f"Invalid IOR program replay for {backend}")
    sequence = re.search(r"^Optical animation, (\d+) frames, (\d+) reverse seeks, (\d+) rebuilds$",
                         output, re.MULTILINE)
    if not sequence or tuple(map(int, sequence.groups())) != (24, 24, 0):
        raise ValueError(f"Invalid animated refraction sequence for {backend}")
    glass = re.search(r"^Glass animation, (\d+) frames, (\d+) reverse seeks, (\d+) rebuilds$",
                      output, re.MULTILINE)
    if not glass or tuple(map(int, glass.groups())) != (24, 24, 0):
        raise ValueError(f"Invalid animated Glass BSDF sequence for {backend}")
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
    matte = re.search(r"^Holdout matte, (\d+) weight edits, (\d+) replacements, (\d+) rebuilds$",
                      output, re.MULTILINE)
    if not matte or tuple(map(int, matte.groups())) != (15, 15, 0):
        raise ValueError(f"Invalid holdout replay for {backend}")
    return dict(backend=backend, holdoutEdits=int(matte[1]), holdoutSwaps=int(matte[2]),
                holdoutRebuilds=int(matte[3]), cameraEdits=int(camera[1]), cameraRebuilds=int(camera[2]), layouts=layouts, swaps=swaps, builds=builds, rebuilds=rebuilds,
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
                iorEdits=int(index[1]), iorRebuilds=int(index[2]),
                opticalFrames=int(sequence[1]), opticalSeeks=int(sequence[2]),
                opticalRebuilds=int(sequence[3]),
                glassFrames=int(glass[1]), glassSeeks=int(glass[2]), glassRebuilds=int(glass[3]),
                groupReplacements=int(groups[1]), groupRebuilds=int(groups[2]),
                anisotropyEdits=int(tangent[1]), anisotropyRebuilds=int(tangent[2]),
                metallicReplays=int(edits[1]), metallicRebuilds=int(edits[2]),
                capacity=None if backend == "dawn" else 2)


def playback_timing(backend, output, family="displacement"):
    """Validate the per-frame history before reporting a warmed playback rate."""
    # Both glass generators use the same native measurement loop and log tags.
    # Retain the selected graph family in the metadata and timing directory.
    workload = "glass" if family == "glass-shared" else family
    label = {"displacement": "Displacement", "vector-displacement": "Vector Displacement",
             "tangent": "Tangent Displacement", "named-attribute": "Attribute Displacement",
             "world-output": "World Output", "wireframe": "Wireframe", "toon": "Toon",
             "sheen": "Sheen", "glass": "Glass", "random": "Random", "adjustment": "Adjustment",
             "image-signal": "ImageSignal", "image-uv": "ImageUV", "image-lit": "ImageLit", "holdout": "Holdout"}[workload]
    world = family == "world-output"
    header = re.search("^" + label + r" 1280x720 warmup 12 first ([0-9.eE+-]+) builds (\d+) rebuilds 0$",
                       output, re.MULTILINE)
    tag = {"world-output": "World", "wireframe": "Wire", "toon": "Toon", "sheen": "Sheen",
           "glass": "Glass", "random": "Random", "adjustment": "Adjustment",
           "image-signal": "ImageSignal", "image-uv": "ImageUV", "image-lit": "ImageLit", "holdout": "Holdout"}.get(workload, "Height")
    frames = re.findall("^" + tag + r" frame (\d+) ([0-9.eE+-]+) ([0-9.eE+-]+)$", output, re.MULTILINE)
    if not header or [int(f[0]) for f in frames] != list(range(120)):
        raise ValueError(f"Incomplete {family} playback for {backend}")
    times = [float(f[1]) for f in frames]
    edits = [float(f[2]) for f in frames]
    if not all(math.isfinite(t) and 0 < edit <= 1000 * t for t, edit in zip(times, edits)):
        raise ValueError(f"Invalid {family} timings for {backend}")
    if workload == "adjustment" and "Curve edits 16 frames, 2 restores, 0 rebuilds" not in output.splitlines():
        raise ValueError(f"Missing in-place curve edits for {backend}")
    if workload == "adjustment" and "Curve handles 12 frames, 1 restore, 0 rebuilds" not in output.splitlines():
        raise ValueError(f"Missing live curve handle changes for {backend}")
    if workload == "adjustment" and "Curve point 4 frames, 0 rebuilds" not in output.splitlines():
        raise ValueError(f"Missing individual point changes for {backend}")
    if workload in ("image-signal", "image-uv") and "Image edits 16 frames, 2 restores, 0 rebuilds" not in output.splitlines():
        raise ValueError(f"Missing in-place image edits for {backend}")
    randomized = workload in ("random", "adjustment", "image-signal", "image-uv", "image-lit", "holdout", "glass")
    return dict(driver=backend, worldOutput=world, wireframe=family == "wireframe", toon=family == "toon", sheen=family == "sheen",
                randomized=randomized, holdout=family == "holdout", imageSignal=family in ("image-signal", "image-uv"), imageUv=family == "image-uv",
                imageLit=family == "image-lit",
                glass=family == "glass", glassShared=family == "glass-shared", adjustment=family == "adjustment",
                displacement=not world and not randomized and workload not in ("wireframe", "toon", "sheen"),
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
    animation.add_argument("--image-lit", action="store_true",
                           help="Drive glossy and diffuse or Principled spheres with dependent texture lookups")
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
    animation.add_argument("--fabric", action="store_true",
                           help="Measure curved velvet and microfiber materials in the studio scene")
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
    parser.add_argument("--holdout-audit", action="append", default=[], choices=graph_devices,
                        help="Compare 128 emissive and sunlit holdout graphs and their alpha with Blender")
    parser.add_argument("--scatter-audit", action="append", default=[], choices=graph_devices,
                        help="compare seeded compound fiber closures in four orientations")
    parser.add_argument("--volume-live", action="append", default=[], choices=forward_graph_devices,
                        help="Replay live volume-only and refractive graph edits at 1280 by 720")
    parser.add_argument("--portal-audit", action="append", default=[], choices=graph_devices,
                        help="Compare world-space ray portals and forward transparency with Blender")
    parser.add_argument("--ao-audit", action="append", default=[], choices=graph_devices,
                        help="Compare Ambient Occlusion node graphs with Cycles or EEVEE")
    parser.add_argument("--raycast-audit", action="append", default=[], choices=graph_devices,
                        help="Compare material Raycast queries with Cycles or EEVEE")
    parser.add_argument("--bevel-audit", action="append", default=[], choices=graph_devices,
                        help="Compare connected Bevel normals and diffuse surfaces with Blender")
    parser.add_argument("--volume-scatter-audit", action="append", default=[], choices=graph_devices,
                        help="Check volume phases, emission, path depth and 72 Blender material graphs")
    parser.add_argument("--volume-audit", action="append", default=[], choices=graph_devices,
                        help="Compare 64 homogeneous media with and without refractive surfaces")
    parser.add_argument("--sheen-audit", action="append", default=[], choices=graph_devices,
                        help="compare microfiber and Ashikhmin velvet BSDFs against Blender")
    parser.add_argument("--toon-audit", action="append", default=[], choices=graph_devices,
                        help="compare diffuse and glossy Toon BSDFs against Blender")
    parser.add_argument("--glass-audit", action="append", default=[], choices=graph_devices,
                        help="Compare front, back, oblique and randomly layered Glass BSDFs")
    parser.add_argument("--refraction-audit", action="append", default=[], choices=graph_devices,
                        help="Compare fixed and runtime refraction inputs at normal and oblique incidence in three 64-material grids")
    parser.add_argument("--group-audit", action="append", default=[], choices=graph_devices,
                        help="Compare shared nested groups and republished instances with Blender")
    parser.add_argument("--world-output-audit", action="append", default=[], choices=["cpu", *trace_devices],
                        help="Compare direct and mirror views of a World Output against Cycles")
    parser.add_argument("--holdout-live", action="append", default=[], choices=forward_graph_devices,
                        help="Replay 120 frames of masked random graphs over a background at 720p")
    parser.add_argument("--adjustment-live", action="append", default=[], choices=forward_graph_devices,
                        help="Replay dynamic color and mapping graphs at 720p in both directions")
    parser.add_argument("--image-lit-live", action="append", default=[], choices=forward_graph_devices,
                        help="Replay dependent texture reads on two lit surface lobes at 720p")
    parser.add_argument("--image-uv-live", action="append", default=[], choices=forward_graph_devices,
                        help="Replay dependent texture reads, update UVs and restore previous frames")
    parser.add_argument("--image-signal-live", action="append", default=[], choices=forward_graph_devices,
                        help="Replay sampled RGBA and light path graphs in both directions at 720p")
    parser.add_argument("--random-live", action="append", default=[], choices=forward_graph_devices,
                        help="Replace all nodes on a rotating plane and replay in reverse at 720p")
    parser.add_argument("--glass-live", action="append", default=[], choices=forward_graph_devices,
                        help="Render 60 seeded glass mixtures in both orders at 720p")
    parser.add_argument("--glass-shared-live", action="append", default=[], choices=forward_graph_devices,
                        help="Replay 60 glass graphs sharing UV, checker and ray inputs in both orders at 720p")
    parser.add_argument("--sheen-live", action="append", default=[], choices=forward_graph_devices,
                        help="time animated fiber colors, roughness, distribution edits and graph swaps")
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
    parser.add_argument("--roughness-audit", action="append", default=[], choices=graph_devices,
                        help="Compare independent Principled diffuse and specular width graphs")
    parser.add_argument("--ies-direction-audit", action="append", default=[], choices=graph_devices,
                        help="Live measured photometric directions, gain and profile replacements")
    parser.add_argument("--transmission-width-audit", action="append", default=[], choices=graph_devices,
                        help="Compare Principled widths with partial transmission and varying metalness")
    parser.add_argument("--transmission-back-audit", action="append", default=[], choices=graph_devices,
                        help="Compare tinted Principled glass with a second light behind the surface")
    parser.add_argument("--translucent-audit", action="append", default=[], choices=graph_devices,
                        help="Compare backlit diffuse transmission and mixed shader responses")
    parser.add_argument("--adjustment-audit", action="append", default=[], choices=graph_devices,
                        help="Compare 64 dynamic color and mapping graphs at four inclinations")
    parser.add_argument("--curve-audit", action="append", default=[], choices=graph_devices,
                        help="Compare 64 off-grid scalar, vector and RGB curve graphs at four inclinations")
    parser.add_argument("--curve-handle-audit", action="append", default=[], choices=graph_devices,
                        help="Compare automatic, clamped and mixed curve handles with both extension modes")
    parser.add_argument("--image-lit-audit", action="append", default=[], choices=graph_devices,
                        help="Compare 64 layered materials driven by two texture lookups at four inclinations")
    parser.add_argument("--image-uv-audit", action="append", default=[], choices=graph_devices,
                        help="Compare 64 dependent texture graphs at four inclinations")
    parser.add_argument("--image-signal-audit", action="append", default=[], choices=graph_devices,
                        help="Compare 64 sampled RGBA and light path graphs at four inclinations")
    parser.add_argument("--random-audit", action="append", default=[], choices=graph_devices,
                        help="Compare 128 seeded scalar and vector graphs at four angles")
    parser.add_argument("--program-audit", action="append", default=[], choices=graph_devices,
                        help="Compare 512 program probes with Cycles or both EEVEE normal formats")
    parser.add_argument("--live", choices=forward_graph_devices, action="append", default=[],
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
    external_devices = ("VULKAN", "VULKANRT", "WEBGPU", "DX12", "DX12RT")
    parser.add_argument("--gpu-reference", "--vulkan-reference",
                        choices=["CPU", "CUDA", "METALRT", "METAL"],
                        default="METAL" if sys.platform == "darwin" else None,
                        help="Cycles device for Vulkan, Dawn and DX12 comparisons (Metal on macOS)")
    parser.add_argument("--compare", choices=["CPU", "CUDA", "METALRT", "METAL", "EEVEE",
                                             *external_devices, "EEVEE_VULKAN"],
                        action="append", default=[])
    parser.add_argument("--path-runs", type=int, default=1,
                        help="Repeat warmed path comparisons and pool all measured frames")
    parser.add_argument("--trace-control", action="store_true",
                        help="Repeat --image-lit with separate programs on each path device")
    parser.add_argument("--quality-spp", type=int,
                        help="Compare 16 and 24 SPP against one higher-SPP Cycles frame")
    parser.add_argument("--hd", action="store_true", help="Compare still frames at 1280 by 720")
    parser.add_argument("--procedural", action="store_true", help="Use UV-dependent materials for comparisons")
    args = parser.parse_args()
    if "NXR_TEST_RUN_DIR" not in os.environ:
        parser.error("Run through python3 benchmark/run-clean.py")
    fixtures = {"closure": args.closure_audit, "group": args.group_audit}
    convergence = [family for family, targets in fixtures.items() if "cpu" in targets]
    if args.closure_convergence and not convergence:
        parser.error("--closure-convergence requires --closure-audit cpu or --group-audit cpu")
    if (args.compare or args.translator or args.audit or args.program_audit or args.random_audit or
            args.adjustment_audit or args.curve_audit or args.curve_handle_audit or args.image_signal_audit or
            args.image_uv_audit or args.image_lit_audit or args.holdout_audit or
            args.closure_audit or args.translucent_audit or args.metallic_audit or
            args.roughness_audit or args.ies_direction_audit or args.transmission_width_audit or
            args.transmission_back_audit or args.ao_audit or
            args.raycast_audit or args.bevel_audit or
            args.portal_audit or args.volume_audit or args.volume_scatter_audit or args.world_output_audit or args.wireframe_audit or args.named_attribute_audit or args.camera_audit or args.tangent_audit or args.vector_displacement_audit or args.displacement_audit or args.transform_audit or args.object_audit or args.color_audit or args.attribute_audit or args.geometry_audit or args.group_audit or args.scatter_audit or args.sheen_audit or args.toon_audit or args.glass_audit or args.refraction_audit) and not args.blender:
        parser.error("Reference comparisons require --blender")
    if args.quality_spp is not None and (args.quality_spp <= 24 or not args.compare
                                         or any(name.startswith("EEVEE") for name in args.compare)):
        parser.error("--quality-spp needs path comparisons and more than 24 samples")
    if args.path_runs < 1 or (args.path_runs != 1 and not any(
            not backend.startswith("EEVEE") for backend in args.compare)):
        parser.error("--path-runs needs a positive count and a path comparison")
    if args.trace_control and (not args.image_lit or not any(
            not backend.startswith("EEVEE") for backend in args.compare)):
        parser.error("--trace-control requires --image-lit and at least one path comparison")
    if args.hd and not args.compare:
        parser.error("--hd requires --compare")
    if not args.gpu_reference and any(item in external_devices for item in args.compare):
        parser.error("Choose the matching Cycles device using --gpu-reference")
    plays = [("displacement", name) for name in dict.fromkeys(args.displacement_live)]
    plays.extend(("vector-displacement", name) for name in dict.fromkeys(args.vector_displacement_live))
    plays.extend(("tangent", name) for name in dict.fromkeys(args.tangent_live))
    plays.extend(("named-attribute", name) for name in dict.fromkeys(args.named_attribute_live))
    plays.extend(("holdout", name) for name in dict.fromkeys(args.holdout_live))
    plays.extend(("adjustment", name) for name in dict.fromkeys(args.adjustment_live))
    plays.extend(("image-lit", name) for name in dict.fromkeys(args.image_lit_live))
    plays.extend(("image-uv", name) for name in dict.fromkeys(args.image_uv_live))
    plays.extend(("image-signal", name) for name in dict.fromkeys(args.image_signal_live))
    plays.extend(("random", name) for name in dict.fromkeys(args.random_live))
    plays.extend(("glass", name) for name in dict.fromkeys(args.glass_live))
    plays.extend(("glass-shared", name) for name in dict.fromkeys(args.glass_shared_live))
    plays.extend(("sheen", name) for name in dict.fromkeys(args.sheen_live))
    plays.extend(("toon", name) for name in dict.fromkeys(args.toon_live))
    plays.extend(("wireframe", name) for name in dict.fromkeys(args.wireframe_live))
    plays.extend(("world-output", name) for name in dict.fromkeys(args.world_output_live))
    if args.live_runs < 1 or (args.live_runs != 1 and not (args.live or plays or args.webgpu_shadow_live or args.volume_live)):
        parser.error("--live-runs needs a positive count and a live workload")
    if not math.isfinite(args.target_fps) or args.target_fps <= 0:
        parser.error("Target FPS must be positive")
    if args.image_lit and not (args.live or args.compare):
        parser.error("--image-lit requires --live or --compare")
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
    if args.fabric and not (args.live or args.compare):
        parser.error("--fabric requires --live or --compare")
    if args.spectral and not (args.live or args.compare):
        parser.error("--spectral requires --live or --compare")
    if args.bump and not (args.live or args.compare):
        parser.error("--bump requires --live or --compare")
    if args.program and set(args.live) != {"metal"}:
        parser.error("The compiled program timing workload requires --live metal")
    if args.angular and not args.live:
        parser.error("--angular requires a --live backend")
    if args.report and not (args.blender or args.live or args.webgpu_shadow_live or plays
                            or args.closure_playback or args.raster or args.volume_live):
        parser.error("A report needs a reference, a live workload or raster tests")
    root = Path(os.environ["NXR_TEST_RUN_DIR"])
    failures = []
    tests = build(root, "nerion_render_tests")
    if args.curve_handle_audit:
        with (root / "curve-tables.jsonl").open("wb") as stream:
            subprocess.run([tests, "--curve-tables"], stdout=stream, check=True)
        reference(args.blender, "curve-tables.py", root)
    checks = [tests, "--texture-report", root / "textures.jsonl",
              "--signal-report", root / "shared-signals.json"]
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
    for iteration in range(1, args.live_runs + 1):
        order = plays if iteration % 2 else reversed(plays)
        for family, backend in order:
            command = [tests, f"--{family}-playback", backend]
            if backend == "gles" and args.angle:
                command.append(args.angle)
            result = subprocess.run(command, check=True, stdout=subprocess.PIPE, text=True)
            timing = playback_timing(backend, result.stdout, family)
            key = f"{family}-{backend}"
            output = root / f"live-{key}" if iteration == 1 else root / "repeat" / str(iteration) / key
            output.mkdir(parents=True, exist_ok=True)
            (output / "timing.json").write_text(json.dumps(timing), encoding="utf-8")
            print(f"{family} {backend} run {iteration} {timing['fps']:.1f} FPS, P95 {timing['p95']:.3f} ms")
            if timing["fps"] < args.target_fps or timing["p95"] > 1000 / args.target_fps:
                failures.append(f"{family} playback on {backend} run {iteration} missed the frame budget")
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
        quality_captures = []
        for backend in dict.fromkeys(args.compare):
            label = ("image-lit" if args.image_lit else "falloff" if args.falloff else "ies" if args.ies else "world" if args.world else "fractal" if args.fractal else "cellular" if args.cellular else "fabric" if args.fabric else "spectral" if args.spectral else "bump" if args.bump
                     else "procedural" if args.procedural else "uniform")
            output = root / f"reference-{label}-{backend}"
            output.mkdir(exist_ok=True)
            native = {"EEVEE": "RASTER", "EEVEE_VULKAN": "RASTER_VULKAN"}.get(backend, backend)
            host = (args.gpu_reference if backend in external_devices else
                    "EEVEE" if backend == "EEVEE_VULKAN" else backend)
            print(f"Measuring {label} scene on {native} against {host}", flush=True)
            variant = [] if label == "uniform" else [f"--{label}"]
            if args.hd:
                variant.append("--hd")
            subprocess.run([benchmark, output, native, *variant], check=True)
            control = args.trace_control and host != "EEVEE"
            if control:
                folder = output / "independent"
                folder.mkdir(exist_ok=True)
                subprocess.run([benchmark, folder, native, "--image-lit-independent",
                                *(["--hd"] if args.hd else [])], check=True)
            reference(args.blender, "compare.py", output, host, *(["CONTROL"] if control else []))
            if host != "EEVEE":
                # Only repeat the matched render. The independent program and high-SPP
                # controls retain their own measurements and the first native frame.
                for run in range(2, args.path_runs + 1):
                    repeat = root / "repeat" / str(run) / output.name
                    repeat.mkdir(parents=True, exist_ok=True)
                    subprocess.run([benchmark, repeat, native, *variant], check=True)
                    reference(args.blender, "compare.py", repeat, host)
                    for asset in ("scene.json", "scene.bin", "native.bin"):
                        if (repeat / asset).read_bytes() != (output / asset).read_bytes():
                            failures.append(f"{backend} {asset} changed on path run {run}")
            if args.quality_spp:
                extra = output / "extra"
                extra.mkdir(exist_ok=True)
                subprocess.run([benchmark, extra, native, *variant, "--extra-samples"], check=True)
                quality_captures.append(output)
        if args.quality_spp:
            reference(args.blender, "compare.py", root / "quality", "QUALITY",
                      str(args.quality_spp), *quality_captures)
        for iteration in range(1, args.live_runs + 1):
            order = args.live if iteration % 2 else reversed(args.live)
            for backend in order:
                first = root / f"live-{backend}"
                output = first if iteration == 1 else root / "repeat" / str(iteration) / backend
                output.mkdir(parents=True, exist_ok=True)
                workload = ("LIVE_IMAGE_LIT" if args.image_lit else "LIVE_FALLOFF" if args.falloff else "LIVE_IES" if args.ies else "LIVE_WORLD" if args.world else "LIVE_FRACTAL" if args.fractal else "LIVE_CELLULAR" if args.cellular
                            else "LIVE_FABRIC" if args.fabric else "LIVE_SPECTRAL" if args.spectral else "LIVE_BUMP" if args.bump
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
        if args.image_lit and args.live and args.blender:
            reference(args.blender, "compare.py", root / "lit-lighting", "LIGHTING",
                      *(root / f"live-{api}" for api in dict.fromkeys(args.live)))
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
    volume_runs = []
    volume_frames = {}
    volume_controls = {"volume": [], "volume-glass": []}
    for backend in dict.fromkeys(args.volume_live):
        for iteration in range(args.live_runs):
            for family in volume_controls:
                output = root / f"live-{family}-{backend}-{iteration + 1}"
                output.mkdir(exist_ok=True)
                command = [tests, f"--{family}-live", output, backend]
                if backend == "gles" and args.angle:
                    command.append(args.angle)
                if not capture_audit(command, output, failures):
                    continue
                timing = json.loads((output / "programs.json").read_text(encoding="utf-8"))["forward"]
                print(f"{family} {backend} run {iteration + 1} "
                      f"{timing['fps']:.1f} FPS, P95 {timing['p95Ms']:.3f} ms")
                digest = hashlib.sha256((output / "native.bin").read_bytes()).hexdigest()
                stable = volume_frames.setdefault((backend, family), digest) == digest
                valid = (timing["editFrames"] == timing["frames"] == 60
                         and timing["poolSwaps"] == 15 and timing["rebuilds"] == 0)
                within = (timing["fps"] >= args.target_fps
                          and timing["p95Ms"] <= 1000 / args.target_fps)
                volume_runs.append(dict(backend=backend, family=family, run=iteration + 1,
                                        target=args.target_fps, sha256=digest, stable=stable,
                                        passed=stable and valid and within, **timing))
                if not stable or not valid:
                    failures.append(f"{family} on {backend} changed the image or rebuilt a pipeline")
                if not within:
                    failures.append(f"{family} on {backend} missed the live frame budget")
                if iteration == 0 and args.blender:
                    volume_controls[family].append(output)
    # Do not start Blender or compete for GPU memory between timing runs.
    for family, captures in volume_controls.items():
        if captures:
            for output in captures:
                reference(args.blender, "compare.py", output, "EEVEE")
            reference(args.blender, "compare.py", root / f"{family}-cycles", "VOLUME", *captures)
    if volume_runs:
        (root / "volume-playback.json").write_text(json.dumps(volume_runs), encoding="utf-8")
    # Volume closures need a closed mesh and a different camera budget from
    # the flat catalog. A surface-only audit must never count them as tested.
    volume_devices = dict.fromkeys(["cpu" if name == "cpu-direct" else name
                                    for name in (*args.audit, *args.volume_audit)])
    for backend in volume_devices:
        host = "EEVEE" if backend in forward_graph_devices else "CPU"
        for family in ("volume", "volume-glass"):
            output = root / f"audit-{family}-{backend}"
            output.mkdir(exist_ok=True)
            command = [tests, f"--{family}-audit", output, backend]
            if backend == "gles" and args.angle:
                command.append(args.angle)
            if not capture_audit(command, output, failures):
                continue
            try:
                reference(args.blender, "volume-audit.py", output, host)
            except subprocess.CalledProcessError:
                results = output / "results.json"
                if not results.exists():
                    raise
                failures.append(json.loads(results.read_text(encoding="utf-8"))["summary"])
    for family, devices in (("portal", args.portal_audit), ("ao", args.ao_audit),
                            ("raycast", args.raycast_audit), ("bevel", args.bevel_audit)):
        for backend in dict.fromkeys(devices):
            host = "EEVEE" if backend in forward_graph_devices else "CPU"
            if host == "CPU":
                subprocess.run([tests, f"--{family}-check", backend], check=True)
            output = root / f"{family}-audit-{backend}"
            output.mkdir(exist_ok=True)
            command = [tests, f"--{family}-frames", output, backend]
            if backend == "gles" and args.angle:
                command.append(args.angle)
            if capture_audit(command, output, failures):
                reference(args.blender, f"{family}-audit.py", host, output)
                if family == "ao" and host == "EEVEE":
                    playback = json.loads((output / "ao.json").read_bytes())
                    if (playback["meanFPS"] < args.target_fps
                            or playback["p95ms"] > 1000 / args.target_fps):
                        failures.append(f"{backend} AO edits missed the {args.target_fps:g} FPS budget")
    if args.volume_scatter_audit:
        spectrum = root / "volume-spectrum"
        subprocess.run([tests, "--volume-spectrum", spectrum], check=True)
        reference(args.blender, "volume-spectrum.py", spectrum)
    for backend in dict.fromkeys(args.volume_scatter_audit):
        host = "EEVEE" if backend in forward_graph_devices else "CPU"
        if host == "CPU":
            subprocess.run([tests, "--volume-check", backend], check=True)
            depth = root / f"volume-emission-depth-{backend}"
            depth.mkdir(exist_ok=True)
            if capture_audit([tests, "--coefficient-depth", depth, backend], depth, failures):
                reference(args.blender, "volume-scatter-audit.py", host, "--depth", depth)
        for kind in ("scatter", "phase", "coefficient", "principled-volume"):
            output = root / f"volume-{kind}-{backend}"
            output.mkdir(exist_ok=True)
            command = [tests, f"--{kind}-frames", output, backend]
            if backend == "gles" and args.angle:
                command.append(args.angle)
            if capture_audit(command, output, failures):
                options = {"phase": ["--phases"], "coefficient": ["--coefficients"],
                           "principled-volume": ["--principled"]}.get(kind, [])
                reference(args.blender, "volume-scatter-audit.py", host, *options, output)
                if kind == "phase" and host == "CPU":
                    reference(args.blender, "volume-phase-control.py", host, output)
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
    graph_runs.extend(("holdout-lit", "--holdout-lit-audit", name) for name in dict.fromkeys(args.holdout_audit))
    graph_runs.extend(("holdout", "--holdout-audit", name) for name in dict.fromkeys(args.holdout_audit))
    graph_runs.extend(("adjustment", "--adjustment-audit", name) for name in dict.fromkeys(args.adjustment_audit))
    graph_runs.extend(("curve", "--curve-audit", name) for name in dict.fromkeys(args.curve_audit))
    graph_runs.extend(("curve-handle", "--curve-handle-audit", name)
                      for name in dict.fromkeys(args.curve_handle_audit))
    graph_runs.extend(("image-lit", "--image-lit-audit", name) for name in dict.fromkeys(args.image_lit_audit))
    graph_runs.extend(("image-uv", "--image-uv-audit", name) for name in dict.fromkeys(args.image_uv_audit))
    graph_runs.extend(("image-signal", "--image-signal-audit", name) for name in dict.fromkeys(args.image_signal_audit))
    graph_runs.extend(("random", "--random-audit", name) for name in dict.fromkeys(args.random_audit))
    graph_runs.extend(("closure", "--closure-audit", name) for name in dict.fromkeys(args.closure_audit))
    graph_runs.extend(("translucent", "--translucent-audit", name)
                      for name in dict.fromkeys(args.translucent_audit))
    graph_runs.extend(("scatter", "--scatter-audit", name) for name in dict.fromkeys(args.scatter_audit))
    graph_runs.extend(("sheen", "--sheen-audit", name) for name in dict.fromkeys(args.sheen_audit))
    graph_runs.extend(("toon-normal", "--toon-normal-audit", name) for name in dict.fromkeys(args.toon_audit))
    graph_runs.extend(("toon", "--toon-audit", name) for name in dict.fromkeys(args.toon_audit))
    graph_runs.extend(("toon-shadow", "--toon-shadow-audit", name)
                      for name in dict.fromkeys(args.toon_audit) if name in forward_graph_devices)
    for side in ("front", "back", "tilted", "random", "shared"):
        graph_runs.extend((f"glass-{side}", f"--glass-{side}-audit", name)
                          for name in dict.fromkeys(args.glass_audit))
    graph_runs.extend(("fan", "--fan-audit", name)
                      for name in dict.fromkeys(args.refraction_audit) if name not in forward_graph_devices)
    graph_runs.extend(("oblique", "--oblique-audit", name)
                      for name in dict.fromkeys(args.refraction_audit))
    graph_runs.extend(("optics", "--optics-audit", name)
                      for name in dict.fromkeys(args.refraction_audit))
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
    graph_runs.extend(("roughness", "--roughness-audit", name)
                      for name in dict.fromkeys(args.roughness_audit))
    graph_runs.extend(("ies-direction", "--ies-direction-audit", name)
                      for name in dict.fromkeys(args.ies_direction_audit))
    graph_runs.extend(("transmission-width", "--transmission-width-audit", name)
                      for name in dict.fromkeys(args.transmission_width_audit))
    graph_runs.extend(("transmission-back", "--transmission-back-audit", name)
                      for name in dict.fromkeys(args.transmission_back_audit))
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
                files = ["scene.json", "scene.bin", "programs.json", "native.bin"]
                if family in ("adjustment", "curve", "curve-handle", "image-signal", "image-uv"):
                    files.append("centers.bin")
                if backend == "dawn":
                    files.append("linear.bin")
                for filename in files:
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
