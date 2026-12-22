"""Compare every pixel of deterministic material DAGs with an independently executed Blender scene."""

import json
from pathlib import Path
import runpy
import sys

import bpy
import numpy as np
from bpy_extras.object_utils import world_to_camera_view


def audit_coverage(root, packet, size, capture):
    """Repeat the same Cycles rays with alternating row and column markers on the original meshes."""
    scene = bpy.context.scene
    width, height = packet["size"]
    markers = {}
    seen = set()
    for obj in scene.objects:
        if obj.type != "MESH":
            continue
        points = [obj.matrix_world @ vertex.co for vertex in obj.data.vertices]
        # Use the active Blender projection, including shifted orthographic
        # frusta and perspective probes that span multiple camera depths.
        projected = [world_to_camera_view(scene, scene.camera, p) for p in points]
        col = int(width * sum(p.x for p in projected) / (size * len(projected)))
        row = int(height * sum(1 - p.y for p in projected) / (size * len(projected)))
        if (row, col) in seen or not (0 <= row < height // size and 0 <= col < width // size):
            raise ValueError("Unexpected coverage probe layout")
        seen.add((row, col))
        marker = (row % 2, col % 2)
        if marker not in markers:
            mat = bpy.data.materials.new("Tile marker")
            mat.use_nodes = True
            tree = mat.node_tree
            tree.nodes.clear()
            emission = tree.nodes.new("ShaderNodeEmission")
            emission.inputs["Color"].default_value = (*marker, 1, 1)
            surface = tree.nodes.new("ShaderNodeOutputMaterial").inputs["Surface"]
            tree.links.new(emission.outputs[0], surface)
            markers[marker] = mat
        obj.data.materials[0] = markers[marker]
    if len(seen) * size**2 != width * height:
        raise ValueError("Incomplete coverage probe")
    capture(scene, packet, root / "coverage")
    rgba = np.fromfile(root / "coverage.bin", "<f4").reshape(height, width, 4)
    if not np.isfinite(rgba).all():
        raise ValueError("Invalid tile coverage")
    y, x = np.indices((height, width))
    expected = np.stack((y // size % 2, x // size % 2, np.ones_like(x), np.ones_like(x)), axis=2)
    return np.max(np.abs(rgba - expected), axis=2)


def camera_integral(size, near):
    """Integrate the four camera rows directly over pixel footprints, without a ray sampler."""
    row, column = np.indices((4 * size, 16 * size))
    depth = (3 + row // size).astype(np.float64)
    axial = depth / 8
    tint = np.array([0.85, 0.6, 0.25])
    result = np.zeros((*depth.shape, 4))
    result[:, :, 3] = 1

    def rgb(red, green, blue):
        return np.stack((red, green, blue), axis=-1)

    # Each texel belongs to one planar tile. Integrate only over its own
    # open interior so this control has no ambiguous shared-edge samples.
    nodes, weights = np.polynomial.legendre.leggauss(4)
    samples = list(zip(0.5 * (nodes + 1), 0.5 * weights))
    for u, wu in samples:
        for v, wv in samples:
            x, y = (column + u) / size, (row + v) / size
            radius = np.sqrt(x*x + y*y + depth*depth)
            a, b, c = x / radius, y / radius, depth / radius
            radial = radius / 20
            colors = [a, b, c, axial, radial, rgb(a, b, c), rgb(axial, radial, c), c,
                      radial**2, (radius-depth)/20, rgb(axial, (depth-near)/8, radial),
                      rgb(x, y, depth)/20, axial[..., None]*tint, radial[..., None]*tint,
                      (1-c[..., None])*tint, rgb(y, x, depth)*axial[..., None]/20]
            for index, value in enumerate(colors):
                columns = slice(index*size, (index+1)*size)
                pixels = value if value.ndim == 3 else value[..., None]
                result[:, columns, :3] += wu*wv*pixels[:, columns, :]
    return result


def named_attribute_integral(size):
    """Integrate the 16 path expressions directly from their authored inputs."""
    # All expressions are affine inside each tile. Both products have a
    # constant factor, so evaluating at the pixel center gives the exact mean.
    result = np.ones((size * 4, size * 16, 4), dtype=np.float64)
    y, x = np.indices((size, size))
    u, v = (x + 0.5) / size, (y + 0.5) / size
    unit = np.ones_like(u)
    zero = np.zeros_like(u)
    color = np.stack((0.125 + 0.5*u, unit*0.25, 0.75 - 0.25*v), -1)
    uv = np.stack((u, v, zero), -1)
    local = np.stack((u, 1 - v, unit*0.5), -1)
    missing = (uv*0, unit, zero)
    rgba = (color, 0.375 + 0.5*v, color.mean(axis=-1))
    coords = (uv, unit, u)
    for row, (paint, detail) in enumerate(((rgba, coords), (coords, rgba),
                                            (missing, coords), (rgba, missing))):
        gain = 0.125 + 0.25*row
        tint = np.array([0.25, gain, 1-gain]) if row != 2 else np.zeros(3)
        glow = np.array([0.75, 0.5, 0.25])
        cells = [paint[0], paint[0], np.stack((paint[2], paint[1], paint[2]), -1),
                 detail[0], np.stack((detail[2], detail[1], detail[0][..., 1]), -1),
                 [1, 0, 0], local, tint, [tint.mean(), 0.625 if row != 2 else 0, gain],
                 np.array([gain, 0.5, 0.25])*0.75, tint, np.array([0.75, 0.25, 0.5])*0.625,
                 paint[0]*tint, np.stack((paint[1], detail[0][..., 0], unit*0.5), -1),
                 glow*gain, tint*paint[1][..., None]]
        for col, cell in enumerate(cells):
            result[row*size:(row+1)*size, col*size:(col+1)*size, :3] = cell
    return result


def color_integral(size):
    """Compute exact pixel averages for affine RGBA and products of two affine channels."""
    result = np.zeros((4 * size, 16 * size, 4), dtype=np.float64)
    result[..., 3] = 1
    y, x = np.mgrid[:size, :size]
    zeros = np.zeros((size, size, 4), dtype=np.float64)
    tint = np.array([0.75, 0.5, 0.25])
    # The largest degree in either coordinate is two. Two Gauss points
    # on each axis integrate through degree three, including premultiplication.
    offsets = (0.5 - np.sqrt(1 / 12), 0.5 + np.sqrt(1 / 12))
    for dx in offsets:
        for dy in offsets:
            u, v = (x + dx) / size, (y + dy) / size
            gradient = np.stack((0.25 + 0.25*u, 0.125 + 0.25*v, 0.875 - 0.5*u, 0.75 - 0.375*v), -1)
            for row, active in enumerate((zeros + [0.125, 0.5, 0.875, 0.375], gradient, zeros,
                                          zeros + [0.8125, 0.3125, 0.1875, 0])):
                rgb, alpha = active[..., :3], active[..., 3:]
                paint = active if row in (0, 3) else zeros
                mask = gradient if row == 1 else zeros
                weight = mask[..., 3:]
                red = rgb[..., :1]
                cells = [rgb, alpha, paint[..., :3], paint[..., 3:], mask[..., :3], weight,
                         zeros[..., :3], zeros[..., 3:], active[..., [2, 3, 0]], rgb * alpha,
                         (1-weight)*paint[..., :3] + weight*mask[..., :3],
                         np.stack((paint[..., 0], mask[..., 1], active[..., 3]), -1),
                         tint * alpha, tint * paint[..., 3:], tint * red, rgb * weight]
                for col, data in enumerate(cells):
                    result[row*size:(row+1)*size, col*size:(col+1)*size, :3] += data * 0.25
    return result


def geometry_integral(size):
    """Compute the exact box integral of each affine planar Geometry probe."""
    row, column = np.indices((4 * size, 16 * size))
    band = row // size
    back = band % 2
    tilted = band >= 2
    # The side flip is a half turn about Y followed by normal orientation.
    nx = 0.36 * tilted
    ny = 0.48 * tilted * (1 - 2 * back)
    nz = 1.0 - 0.2 * tilted
    x = (column + 0.5) / (16 * size)
    y = (row + 0.5) * 0.1875 / size
    z = (1 - band) * 0.1875 + 0.625
    bias_y = 0.4375 + 0.375 * ny
    normal = np.stack((nx, ny, nz), axis=-1)
    axis = np.broadcast_to([0., 0., 1.], normal.shape)
    glow = np.array([0.83, 0.61, 0.22])
    # Snell's law and unpolarized reflectance for the two Layer Weight interfaces.
    eta = np.where(back, 0.75, 1 / 0.75)
    transmitted = np.sqrt(1 - (1 - nz**2) / eta**2)
    rs = (nz - eta * transmitted) / (nz + eta * transmitted)
    rp = (eta * nz - transmitted) / (eta * nz + transmitted)
    incidence = np.stack((1 - nz, np.full_like(x, (0.35 / 2.35)**2), 0.5 * (rs**2 + rp**2)), axis=-1)
    colors = [x, y, z, normal, axis, axis, back, 0.4375 + 0.375 * nx, bias_y,
              0.4375 + 0.375 * nz, 0.4375 + 0.375 * axis, incidence,
              glow * back[..., None], glow * nz[..., None], glow * y[..., None],
              np.stack((x, y, bias_y), axis=-1) * z[..., None]]
    result = np.ones((*band.shape, 4))
    for index, color in enumerate(colors):
        tile = slice(index * size, (index + 1) * size)
        result[:, tile, :3] = color[:, tile] if color.ndim == 3 else color[:, tile, None]
    return result


def control_delta(cases, size, threshold, error, key):
    """Record an independent full-frame comparison without modifying primary pass flags."""
    if not np.isfinite(error).all():
        raise ValueError(f"Nonfinite control error for {key}")
    for tile in cases:
        x, y = tile["x"], tile["y"]
        tile[key] = float(error[y:y+size, x:x+size].max())
    return dict(passed=sum(t[key] <= threshold for t in cases),
                maximum=float(error.max()), mae=float(error.mean()))


def compare(root, backend):
    """Keep all edges and report the worst observable channel of each program and pose."""
    high_quality = backend == "EEVEE_HQ"
    if high_quality:
        backend = "EEVEE"
    if backend not in ("CPU", "EEVEE"):
        raise ValueError("Choose CPU, EEVEE or EEVEE_HQ")
    engine = "Cycles" if backend == "CPU" else "EEVEE"
    data = json.loads((root / "programs.json").read_text(encoding="utf-8"))
    scene = json.loads((root / "scene.json").read_text(encoding="utf-8"))
    size = data["tileSize"]
    width, height = scene["size"]
    cases = data["tiles"]
    catalog = Path(__file__).resolve().parents[2] / "components/nerion-render/shader/node-catalog.json"
    schema = json.loads(catalog.read_text(encoding="utf-8"))
    operations = schema["math"]["properties"]["operation"]
    labels = [f"seed{i}" for i in range(16)] + operations + [
        "deep", "wide", "alias", "negativePower", "zeroDivisors", "zeroWidth", "clamped"]
    labels += [
        "rampLinear", "rampSmooth", "rampStep", "rampAlpha", "mixThenMath", "mapRange",
        "smoother", "clampBounds", "mixFactors", "colorCycle", "varyingTint", "jointRadiance",
        "inverted", "levels", "squeeze", "luminance", "colorProduct", "splitVector",
    ]
    labels += schema["vectorMath"]["properties"]["operation"]
    labels += sorted(schema["lightPath"]["outputs"]) + ["pathFacing"]
    is_closure = bool(cases) and cases[0]["node"] == "closure"
    if is_closure:
        labels = ["diffuseGloss", "glossWidths", "twoMaps", "uvMask",
                  "sharedBranch", "principledMix", "emissionMix", "facingMix"]
        labels += ["add_" + label for label in labels]
        if any(tile["node"] != "closure" or
               not np.isclose(tile["point"][0], 0.2 * (1 + i // 16))
               for i, tile in enumerate(cases)):
            raise ValueError("Expected complete closure grid at four weights")
    translucent = bool(cases) and cases[0]["node"] == "translucent"
    if translucent:
        labels = ["transmit", "reflect", "default", "pattern", "mix", "add", "mixReverse",
                  "twoColors", "twoTransmitters", "glossMix", "mask", "gain", "fresnel", "shared",
                  "nested", "layerColor"]
        if any(t["node"] != "translucent" or not np.isclose(t["point"][0], 0.2 * (1 + i // 16))
               for i, t in enumerate(cases)):
            raise ValueError("Invalid translucent surface grid")
    metallic = bool(cases) and cases[0]["node"] == "metallic"
    if metallic:
        labels = ["default", "iron", "copper", "singleCopper", "custom", "singleCustom",
                  "whiteEdge", "blackEdge", "tinted", "singleTinted", "colorMap", "roughnessMap",
                  "mixed", "added", "masked", "restored"]
        if any(t["node"] != "metallic" or not np.isclose(t["point"][0], 0.2 * (1 + i // 16))
               for i, t in enumerate(cases)):
            raise ValueError("Invalid metallic surface grid")
    transforms = bool(cases) and cases[0]["node"] == "vectorTransform"
    displacement = bool(cases) and cases[0]["node"] == "displacement"
    vector_offset = bool(cases) and cases[0]["node"] == "vectorDisplacement"
    tangent = bool(cases) and cases[0]["node"] == "tangent"
    if transforms or displacement or vector_offset or tangent:
        spaces = ("WORLD", "OBJECT", "CAMERA")
        labels = [f"{kind}.{source}.{target}" for kind in ("VECTOR", "POINT", "NORMAL")
                  for source in spaces for target in spaces]
        labels += ["geometryNormal", "roundTrip", "objectOrigin", "cameraDepth", "mixWeight"]
        if displacement:
            modes = ("implicit", "inward", "custom", "linked", "uvHeight", "nested", "scalar", "mixWeight")
            labels = [f"{mode}.{space}" for mode in modes for space in ("OBJECT", "WORLD")]
            if not all(any(node["type"] == "displacement" for node in graph)
                       for graph in scene["graphs"]):
                raise ValueError("Missing Displacement node in source material")
        if vector_offset:
            labels = [f"{mode}.{space}" for mode in ("axes", "inward", "linked", "nested", "uv")
                      for space in ("TANGENT", "OBJECT", "WORLD")] + ["mixWeight.TANGENT"]
            if not all(any(node["type"] == "vectorDisplacement" for node in graph)
                       for graph in scene["graphs"]):
                raise ValueError("Missing Vector Displacement in source material")
        if tangent:
            labels = ["radialX", "radialY", "radialZ", "active", "uv0", "detail", "missing", "normalCross",
                      "toLocal", "toCamera", "signedUv", "radialPair", "radialAndUV", "height", "scalar", "mixWeight"]
            if not all(any(node["type"] == "tangent" for node in graph) for graph in scene["graphs"]):
                raise ValueError("Missing Tangent node in source material")
            if {entry["uvLayer"] for entry in scene["materials"]} != {"UV0", "Detail"}:
                raise ValueError("Missing primary UV names in tangent probes")
        factors = [0.5, 1, 2, 0.25]
        if len(cases) != len(labels) * 4 or scene["forward"] != [-1, 0, 0] or any(
                t["node"] != cases[0]["node"] or
                t["point"] != [factors[(i // 16 + j) % 4] for j in range(3)]
                for i, t in enumerate(cases)):
            raise ValueError("Invalid space probe grid or camera basis")
    object_info = bool(cases) and cases[0]["node"] == "objectInfo"
    if object_info:
        labels = ["location", "color", "alpha", "objectIndex", "materialIndex", "random",
                  "repeat", "reorder", "indices", "premultiply", "mixed", "randomGain",
                  "mixAlpha", "mixRandom", "mixIndex", "mixTint"]
        if len(cases) != 64 or any(t["node"] != "objectInfo" or
                                   t["point"] != [row, 1 + 4 * row, 14 - 3 * row]
                                   for i, t in enumerate(cases) for row in [i // 16]):
            raise ValueError("Invalid Object Info grid")
        for i, entry in enumerate(scene["materials"]):
            row, col = divmod(i, 16)
            info = entry["object"]
            if (info["name"] != f"Probe{i}" or info["index"] != 1 + 4 * row or
                    info["materialIndex"] != 14 - 3 * row or
                    info["origin"] != [col + 0.5, -row - 0.5, row / 8]):
                raise ValueError("Object Info inputs changed during capture")
    named = bool(cases) and cases[0]["node"] == "attribute"
    if named:
        labels = ["paint", "paintVector", "paintFactorAlpha", "detail", "detailFactorAlpha",
                  "missing", "local", "object", "objectChannels", "display", "instancer",
                  "viewLayer", "product", "mixedDomains", "mixFactor", "mixColor"]
        if len(cases) != 64 or any(t["node"] != "attribute" or
                                   t["point"] != [row, 0.125 + row * 0.25, int(row != 2)]
                                   for i, t in enumerate(cases) for row in [i // 16]):
            raise ValueError("Invalid named attribute grid")
        if scene["viewAttributes"]["Tint"] != [0.75, 0.25, 0.5, 0.625]:
            raise ValueError("Missing view layer properties")
        streams = [("Paint", "Detail"), ("Detail", "Paint"), ("", "Detail"), ("Paint", "UV0")]
        for i, m in enumerate(scene["materials"]):
            row = i // 16
            if (m["colorLayer"], m["uvLayer"]) != streams[row]:
                raise ValueError("Unexpected named stream order")
            if i % 16 != 6:
                props = m["object"]["attributes"]
                if props["Gain"][0] != 0.125 + row * 0.25 or ("Tint" in props) != (row != 2):
                    raise ValueError("Missing object attributes")
    color_layers = bool(cases) and cases[0]["node"] == "colorLayers"
    if color_layers:
        labels = ["active", "alpha", "paint", "paintAlpha", "mask", "maskAlpha",
                  "missing", "missingAlpha", "channels", "premultiply", "namedMix", "combined",
                  "mixAlpha", "mixNamed", "mixRed", "layerAndWeight"]
        if len(cases) != 64 or any(t["node"] != "colorLayers" or
                                   t["point"] != [row, int(row == 1), int(row != 2)]
                                   for i, t in enumerate(cases) for row in [i // 16]):
            raise ValueError("Invalid mesh color grid")
        layers = [m["colorLayer"] for m in scene["materials"]]
        if layers != [name for name in ("Paint", "Mask", "", "Paint") for _ in range(16)]:
            raise ValueError("Captured mesh color bindings do not match the input layers")
    attributes = bool(cases) and cases[0]["node"] == "meshAttributes"
    if attributes:
        labels = ["parametric", "weightA", "weightB", "weightC", "tangent", "tangentX",
                  "tangentY", "tangentZ", "pointiness", "island", "joint", "jointFrame",
                  "mixPointiness", "mixIsland", "mixCorner", "mixTangent"]
        heights = [0, 0.125, 0.375, -0.375]
        if any(t["node"] != "meshAttributes" or t["point"] != [heights[i // 16], 2, 4]
               for i, t in enumerate(cases)):
            raise ValueError("Invalid split-mesh topology or fold heights")
    geometry = bool(cases) and cases[0]["node"] == "geometry"
    if geometry:
        labels = ["positionX", "positionY", "positionZ", "normal", "trueNormal", "incoming",
                  "backfacing", "normalX", "normalY", "normalZ", "direction", "incidence",
                  "mixSide", "mixNormal", "mixPosition", "mixedFrame"]
        if any(t["node"] != "geometry" or t["point"] != [1 - row, row % 2, row // 2]
               for i, t in enumerate(cases) for row in [i // 16]):
            raise ValueError("Invalid geometry orientation or depth")
    camera = bool(cases) and cases[0]["node"] == "cameraData"
    if camera:
        labels = ["viewX", "viewY", "viewZ", "depth", "distance", "direction", "coordinates",
                  "depthOverDistance", "radiusSquared", "axialGap", "firstSegment", "colorGain",
                  "mixDepth", "mixDistance", "mixView", "combined"]
        if any(t["node"] != "cameraData" or t["point"][0] != 3 + i // 16
               for i, t in enumerate(cases)):
            raise ValueError("Invalid camera data grid")
    refraction = bool(cases) and cases[0]["node"] == "refraction"
    if refraction:
        labels = ["beckmann", "ggx", "lowIor", "highIor", "clear", "unit", "external", "tint",
                  "gain", "pathRoughness", "mask", "layer", "sum", "group", "replaced", "restored"]
        if any(t["node"] != "refraction" or not np.isclose(t["point"][0], 0.58 + 0.07 * (i // 16))
               for i, t in enumerate(cases)):
            raise ValueError("Invalid refraction grid")
    grouped = bool(cases) and cases[0]["node"] == "group"
    if grouped:
        labels = ["default", "override", "connected", "nested", "shared", "twoOutputs", "vector",
                  "converted", "surface", "uv", "facing", "camera", "edited", "rewired", "replaced", "restored"]
        if any(t["node"] != "group" or not np.isclose(t["point"][0], 0.2 * (1 + i // 16))
               for i, t in enumerate(cases)):
            raise ValueError("Invalid group instance grid")
        if not all(any(n["type"] == "group" and n["definition"]["nodes"] for n in g)
                   for g in scene["graphs"]):
            raise ValueError("Reference packet must retain source groups")
    toon = bool(cases) and cases[0]["node"] == "toon"
    if toon:
        labels = ["default", "diffuse", "glossy", "smooth", "smoothGlossy", "wide", "hard",
                  "pattern", "sizeMap", "smoothMap", "pathSize", "mix", "sum", "shared",
                  "group", "restored"]
        slopes = [0.0, 0.27, -0.18, 0.49]
        data["tilted"] = cases[0]["tilted"]
        data["fitted"] = cases[0].get("fitted", False)
        if data["fitted"] and not data["tilted"]:
            raise ValueError("A fitted Toon shadow grid needs tilted geometry")
        if any(t["tilted"] != data["tilted"] or t.get("fitted", False) != data["fitted"]
               for t in cases):
            raise ValueError("Mixed normal-only and tilted geometry")
        if any(t["node"] != "toon" or t["socket"] != labels[i % 16] or
               not np.allclose(t["point"], [0.16 + 0.14 * (i // 16), slopes[i // 16], 1])
               for i, t in enumerate(cases)):
            raise ValueError("Unexpected Toon BSDF pose or shader")
        components = {n.get("properties", {}).get("component", "DIFFUSE")
                      for graph in scene["graphs"] for n in graph if n["type"] == "toon"}
        if components != {"DIFFUSE", "GLOSSY"}:
            raise ValueError("Both Toon BSDF axes are required")
    wire = bool(cases) and cases[0]["node"] == "wireframe"
    if wire:
        data["projection"] = "orthographic" if scene["ortho"] else "perspective"
        labels = ["worldFine", "world", "worldWide", "worldSolid", "pixelFine", "pixel",
                  "pixelWide", "pixelSolid", "zero", "inverted", "ramp", "pixelRamp",
                  "union", "shared", "channels", "mixWeight"]
        for i, tile in enumerate(cases):
            row = i // 16
            if tile["node"] != "wireframe" or tile["point"] != [row, 1 + row // 2, 1.25 * (row % 2)]:
                raise ValueError("Invalid wireframe pose")
        units = {node.get("properties", {}).get("usePixelSize", False)
                 for graph in scene["graphs"] for node in graph if node["type"] == "wireframe"}
        if units != {True, False}:
            raise ValueError("Both wireframe width modes are required")
    rows = 8 if transforms else 4 if toon or wire or named or tangent or vector_offset or displacement or is_closure or translucent or metallic or camera or geometry or attributes or color_layers or object_info or grouped or refraction else 32
    if size < 1 or (width, height) != (16 * size, rows * size) or len(cases) != 4 * len(labels):
        raise ValueError("Expected the complete material grid at four settings")
    worker = runpy.run_path(str(Path(__file__).with_name("reference") / "render.py"))
    worker["render"](root, backend, high_quality_normals=high_quality)
    native, reference = [np.fromfile(root / name, "<f4").reshape(height, width, 4).astype(np.float64)
                         for name in ("native.bin", "frame.bin")]
    if not np.isfinite([native, reference]).all() or np.ptp(reference[:, :, :3]) < 0.1:
        raise ValueError("Nonfinite or empty material frame")
    if data.get("encoding") == "sRGB":
        if backend != "EEVEE":
            raise ValueError("An sRGB presentation frame needs an EEVEE reference")
        rgb = np.maximum(reference[:, :, :3], 0.0)
        reference[:, :, :3] = np.where(rgb <= 0.0031308, 12.92 * rgb,
                                       1.055 * np.power(rgb, 1 / 2.4) - 0.055)
    raw = np.abs(native - reference)
    threshold = 1e-4 if backend == "CPU" else 0.0
    if backend == "EEVEE":
        # Quantize only after applying the target transform. Also retain the original delta.
        native, reference = (np.rint(np.clip(image, 0, 1) * 255) / 255 for image in (native, reference))
    delta = np.abs(native - reference)
    for index, tile in enumerate(cases):
        row, seed = divmod(index, 16)
        x, y = tile["x"], tile["y"]
        if (x, y) != (seed * size, row * size) or tile["socket"] != labels[16 * (row // 4) + seed]:
            raise ValueError("Program probe missing or out of order")
        difference = delta[y:y+size, x:x+size]
        dy, dx, channel = np.unravel_index(difference.argmax(), difference.shape)
        i, j = x + int(dx), y + int(dy)
        passed = float(difference.max()) <= threshold
        tile.update(passed=passed, maximum=float(difference.max()), mae=float(difference.mean()),
                    rawMaximum=float(raw[y:y+size, x:x+size].max()), worstPixel=[i, j],
                    failedPixels=int(np.count_nonzero(difference.max(axis=2) > threshold)),
                    testedPixels=size**2, channel="RGBA"[channel], native=native[j, i].tolist(),
                    reference=reference[j, i].tolist())
        if not passed:
            print(f"FAIL {tile['socket']} pose {row % 4} pixel {i},{j} delta {difference.max():.7g}")
    passed = sum(case["passed"] for case in cases)
    if (camera or geometry or color_layers or named) and backend == "CPU":
        # Diagnose sampling disagreement separately from the strict renderer comparison.
        if named:
            integral = named_attribute_integral(size)
        elif color_layers:
            integral = color_integral(size)
        else:
            integral = geometry_integral(size) if geometry else camera_integral(size, scene["near"])
        for label, image in (("native", native), ("cycles", reference)):
            data[label + "Integral"] = control_delta(
                cases, size, threshold, np.abs(integral - image), label + "IntegralMaximum")
            print("Named attribute" if named else "Vertex color" if color_layers else "Geometry" if geometry else "Camera",
                  "footprint integral", label,
                  data[label + "Integral"], flush=True)
        if color_layers or named:
            # Preserve the native frame and seed. Restore the original sample count
            # before measuring shared-edge coverage with the original rays.
            world = bpy.context.scene
            samples = world.cycles.samples
            try:
                world.cycles.samples = samples * 16
                if world.cycles.samples != samples * 16:
                    raise ValueError("Cycles rejected the attribute reference sample count")
                worker["capture"](world, scene, root / "color-resampled")
            finally:
                world.cycles.samples = samples
            image = np.fromfile(root / "color-resampled.bin", "<f4").reshape(native.shape)
            control = control_delta(cases, size, threshold, np.abs(image - native),
                                    "resampledMaximum")
            data["resampledControl"] = dict(samples=samples * 16, **control)
            print("Attribute Cycles resampling", data["resampledControl"], flush=True)
    if (is_closure or translucent or metallic or grouped or refraction) and backend == "CPU":
        # This extra control never replaces the normal MIS render or its failure count.
        # All lights other than the sun have zero geometric coupling to this planar grid.
        world = bpy.context.scene
        if (scene["bounces"] or scene["environment"] or len(scene["lights"]) != 1
                or scene["lights"][0]["distance"] >= 0
                or any(abs((obj.matrix_world @ vertex.co).z) > 1e-6
                       for obj in world.objects if obj.type == "MESH" for vertex in obj.data.vertices)):
            raise ValueError("The direct lighting control requires a coplanar sun-only grid")
        def observe(control):
            """Report a second render without changing the primary error map."""
            worker["capture"](world, scene, root / control)
            image = np.fromfile(root / f"{control}.bin", "<f4").reshape(height, width, 4)
            result = control_delta(cases, size, threshold, np.abs(image - native),
                                   f"{control}Maximum")
            data[f"{control}Control"] = result
            print(f"Cycles {control} control", result, flush=True)

        if translucent or refraction:
            # Coplanar disjoint tiles cannot physically shadow each other.
            if scene["lights"][0]["position"][2] >= 0:
                raise ValueError("The transmission control requires backlighting")
            meshes = [o for o in world.objects if o.type == "MESH"]
            for obj in meshes:
                obj.visible_shadow = False
            observe("shadowless")
            if refraction:
                # Explicit true normals bypass both the smooth normal codec
                # and any custom vertex normals retained by Blender.
                trees = [m.node_tree for m in bpy.data.materials if m.node_tree]
                trees.extend(bpy.data.node_groups)
                overrides = []
                for tree in trees:
                    for node in list(tree.nodes):
                        if node.type == "BSDF_REFRACTION" and not node.inputs["Normal"].is_linked:
                            source = tree.nodes.new("ShaderNodeNewGeometry")
                            tree.links.new(source.outputs["True Normal"], node.inputs["Normal"])
                            overrides.append((tree, source))
                if not overrides:
                    raise ValueError("Missing refraction normals")
                observe("geometric")
                for tree, source in overrides:
                    tree.nodes.remove(source)
            for obj in meshes:
                obj.visible_shadow = True
        if not translucent:
            world.world.cycles.sampling_method = "NONE"
            for material in bpy.data.materials:
                material.cycles.emission_sampling = "NONE"
            observe("direct")
    if backend == "CPU" and passed != len(cases):
        # A separate coverage render explains shared edges without changing any pass or fail.
        coverage = audit_coverage(root, scene, size, worker["capture"])
        bad = delta.max(axis=2) > threshold
        mixed = coverage > 0.5 / scene["samples"]
        data["coverage"] = {"mixedPixels": int(mixed.sum()), "failedPixels": int(bad.sum()),
                            "mixedFailures": int((bad & mixed).sum())}
        for tile in cases:
            i, j = tile["worstPixel"]
            tile["markerDifference"] = float(coverage[j, i])
        print("Cycles tile markers", data["coverage"], flush=True)
    summary = f"{engine} {passed}/{len(cases)} material graphs, RGBA max {delta.max():.7g}"
    data.update(programs=True, highQualityNormals=high_quality, engine=engine, threshold=threshold, version=bpy.app.version_string,
                samples=scene["samples"], bounces=scene["bounces"], summary=summary)
    (root / "results.json").write_text(json.dumps(data, indent=2, allow_nan=False), encoding="utf-8")
    print(summary, flush=True)
    if passed != len(cases):
        raise RuntimeError("Material composition differs from Blender")


if __name__ == "__main__":
    folder, kind = sys.argv[sys.argv.index("--") + 1:]
    compare(Path(folder), kind)
