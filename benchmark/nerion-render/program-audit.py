"""Compare every pixel of deterministic material DAGs with an independently executed Blender scene."""

import json
from pathlib import Path
import runpy
import shutil
import sys
import tempfile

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


def separated_suns(root, scene, capture, combined, prefix):
    """Integrate two delta lights independently, preserving the joint Cycles frame."""
    world = bpy.context.scene
    lamps = [obj for obj in world.objects if obj.type == "LIGHT"]
    if (len(lamps) != 2 or any(lamp.data.type != "SUN" or lamp.data.angle for lamp in lamps)
            or scene["bounces"] or scene["environment"] or any(scene["ambient"])
            or any(scene["background"][:3]) or scene["sky"]
            or any(node["type"] == "emission" or "emissionStrength" in node.get("inputs", {})
                   for graph in scene["graphs"] for node in graph)):
        raise ValueError("Expected direct sun contributions on nonemissive surfaces")
    # The two integrators use different sequences to select a lamp.
    # Compare each emitter separately as well as the unmodified frame.
    result = np.zeros_like(combined)
    result[:, :, 3] = combined[:, :, 3]
    visibility = [lamp.hide_render for lamp in lamps]
    try:
        for index, selected in enumerate(lamps):
            for lamp in lamps:
                lamp.hide_render = lamp != selected
            path = root / f"{prefix}-{index}"
            capture(world, scene, path)
            layer = np.fromfile(path.with_suffix(".bin"), "<f4").reshape(result.shape)
            if (not np.isfinite(layer).all() or np.max(layer[:, :, :3]) <= 0 or
                    not np.array_equal(layer[:, :, 3], result[:, :, 3])):
                raise ValueError("Missing direct light or changed film coverage")
            result[:, :, :3] += layer[:, :, :3]
    finally:
        for lamp, hidden in zip(lamps, visibility):
            lamp.hide_render = hidden
    result.astype("<f4").tofile(root / f"{prefix}-sum.bin")
    return result


def optical_grid(scene, packet, cases, size, meshes):
    """Verify an unoccluded, continuous strip of planar optical probes in world space."""
    width, height = packet["size"]
    columns, rows = width // size, height // size
    if (not packet["ortho"] or packet["radius"] or scene.camera.data.type != "ORTHO"
            or scene.camera.data.dof.use_dof or scene.render.use_border or packet["denoise"]
            or packet["bounds"] != [0, columns, -rows, 0] or packet["forward"] != [0, 0, -1]
            or packet["right"] != [1, 0, 0] or packet["up"] != [0, 1, 0]
            or packet["bounces"] or packet["environment"] or packet.get("worldSource")
            or packet.get("uniformEnvironment") is not None or any(packet["ambient"])
            or np.any(packet["gradients"]) or len(meshes) != len(cases)):
        raise ValueError("Optical controls require one orthographic tile per direct-light probe")

    # A piecewise linear height z(y) cannot meet a shadow ray twice if
    # the ray's vertical speed exceeds the steepest slope times |dy|.
    # Check the actual reconstructed sun and require a point direction.
    slopes = np.array([case["point"][1] for case in cases]).reshape(rows, columns)
    if not np.isfinite(slopes).all() or not np.all(slopes == slopes[:, :1]):
        raise ValueError("Optical rows must have a single finite slope across every column")
    slope = float(np.abs(slopes).max())
    heights = np.r_[0.0, np.cumsum(slopes[:, 0])]
    lights = [obj for obj in scene.objects if obj.type == "LIGHT"]
    if (len(lights) != 1 or lights[0].data.type != "SUN" or lights[0].data.angle != 0
            or not lights[0].data.use_shadow or lights[0].hide_render):
        raise ValueError("Optical controls require one shadow-casting sun of zero angular width")
    direction = np.array([lights[0].matrix_world[i][2] for i in range(3)])
    clearance = float(abs(direction[2]) - slope * abs(direction[1]))
    if (not np.allclose(direction, packet["lights"][0]["position"], atol=1e-6, rtol=0)
            or clearance <= 1e-6 or any(t["point"][2] * direction[2] <= 0 for t in cases)):
        raise ValueError("Optical sun direction does not guarantee an unobstructed height field")

    # Each square covers one complete cell. Its ordered faces must share
    # the bottom-left to top-right diagonal, or the four edges of the fan.
    # All fixture positions and elevations are exact binary fractions.
    fan = cases[0].get("fan", False)
    faces = {(0, 1, 4), (1, 2, 4), (2, 3, 4), (0, 4, 3)} if fan else {(0, 1, 2), (0, 2, 3)}
    cells = set()
    for obj in meshes:
        mesh = obj.data
        if (obj.hide_render or not obj.visible_camera or not obj.visible_shadow or obj.modifiers
                or len(mesh.vertices) != (5 if fan else 4) or len(mesh.polygons) != len(faces)):
            raise ValueError("Unexpected optical grid visibility or tessellation")
        points = [obj.matrix_world @ vertex.co for vertex in mesh.vertices]
        col = int(min(p.x for p in points))
        row = int(-max(p.y for p in points))
        if (row, col) in cells or not (0 <= row < rows and 0 <= col < columns):
            raise ValueError("Duplicate or misplaced optical grid cell")
        cells.add((row, col))
        top, bottom = heights[row:row+2]
        corners = [(col, -row-1, bottom), (col+1, -row-1, bottom),
                   (col+1, -row, top), (col, -row, top)]
        if fan:
            corners.append((col+0.3125, -row-0.40625, top))
        if set(map(tuple, points)) != set(corners):
            raise ValueError(f"Discontinuous optical height field at row {row}, column {col}")
        labels = [corners.index(tuple(p)) for p in points]
        triangles = set()
        for face in mesh.polygons:
            indices = tuple(labels[i] for i in face.vertices)
            start = indices.index(min(indices))
            triangles.add(indices[start:] + indices[:start])
        if triangles != faces:
            raise ValueError("Optical grid winding or shared internal edges changed")
        for p in points:
            q = world_to_camera_view(scene, scene.camera, p)
            projected = (width * q.x, height * (1 - q.y))
            if (not np.allclose(projected, (p.x * size, -p.y * size), atol=1e-4, rtol=0)
                    or not scene.camera.data.clip_start < q.z < scene.camera.data.clip_end):
                raise ValueError("Optical mesh no longer projects to its assigned pixel grid")
    if len(cells) != rows * columns:
        raise ValueError("Missing optical grid cells")
    return dict(maximumSlope=slope, sunClearance=clearance)


def optical_controls(scene, meshes, cases, size, threshold, reference, observe, result):
    """Vary normals and visibility independently, keeping the original comparison untouched."""
    trees = [m.node_tree for m in bpy.data.materials if m.node_tree]
    trees.extend(bpy.data.node_groups)
    kinds = {"ShaderNodeBsdfGlass", "ShaderNodeBsdfRefraction", "ShaderNodeFresnel",
             "ShaderNodeLayerWeight", "ShaderNodeBsdfDiffuse", "ShaderNodeBsdfAnisotropic"}
    overrides = []
    try:
        for obj in meshes:
            obj.visible_shadow = False
        shadowless = observe("shadowless")
        # Include the non-glass branch of a mixed closure. Otherwise a
        # glossy lobe can retain the quantized normal in the control frame.
        for tree in trees:
            for node in list(tree.nodes):
                if node.bl_idname not in kinds:
                    continue
                normal = node.inputs["Normal"]
                if normal.is_linked:
                    raise ValueError("Cannot isolate normals on an explicitly normal-mapped probe")
                source = tree.nodes.new("ShaderNodeNewGeometry")
                overrides.append((tree, source))
                if not tree.links.new(source.outputs["True Normal"], normal).is_valid:
                    raise ValueError("Failed to connect a geometric normal")
        if not overrides:
            raise ValueError("Missing optical normal inputs")
        geometric = observe("geometric")
        for obj in meshes:
            obj.visible_shadow = True
        geometric_shadow = observe("geometricShadow")
    finally:
        for tree, source in overrides:
            tree.nodes.remove(source)
        for obj in meshes:
            obj.visible_shadow = True

    # Pixel centers lie on the shared diagonal exactly when local x+y
    # equals size-1. The off-center fan has no such diagonal. Record both
    # exact changes and changes beyond the unchanged primary threshold.
    y, x = np.indices(reference.shape[:2])
    diagonal = (x % size + y % size == size - 1) & (not cases[0].get("fan", False))
    result.update(diagonalPixels=int(diagonal.sum()), normalInputs=len(overrides))
    for key, a, b in (("originalShadow", reference, shadowless),
                      ("geometricShadow", geometric_shadow, geometric),
                      ("normalOnly", shadowless, geometric)):
        delta = np.abs(a - b).max(axis=2)
        changed = delta != 0
        result[key] = dict(changedPixels=int(changed.sum()),
                           diagonalChangedPixels=int((changed & diagonal).sum()),
                           offDiagonalChangedPixels=int((changed & ~diagonal).sum()),
                           maximum=float(delta.max()), offDiagonalMaximum=float(delta[~diagonal].max(initial=0)),
                           aboveThresholdPixels=int((delta > threshold).sum()))
        if key == "originalShadow":
            for tile in cases:
                i, j = tile["x"], tile["y"]
                region = np.s_[j:j+size, i:i+size]
                tile.update(shadowChangedPixels=int(changed[region].sum()),
                            diagonalShadowChangedPixels=int((changed[region] & diagonal[region]).sum()),
                            shadowMaximum=float(delta[region].max()))
    print("Cycles optical controls", result, flush=True)


def rgb_codes(values, encoding):
    """Encode opaque linear RGB after intermediate storage, never before."""
    rgb = np.maximum(values[:, :, :3], 0.0)
    if encoding == "sRGB":
        rgb = np.where(rgb <= 0.0031308, 12.92 * rgb,
                       1.055 * np.power(rgb, 1 / 2.4) - 0.055)
    return np.rint(np.clip(rgb, 0, 1) * 255)


def attachment_codes(values, encoding):
    """Model two binary16 store modes independently of the captured attachment."""
    half = values.astype(np.float16)
    farther = np.abs(half.astype(np.float64)) > np.abs(values)
    truncated = half.copy()
    truncated[farther] = np.nextafter(half[farther], np.float16(0))
    return (rgb_codes(half.astype(np.float64), encoding),
            rgb_codes(truncated.astype(np.float64), encoding))


def color_precision(centers, native, reference, encoding):
    """Compare the same SVM samples through direct and binary16 output, outside pass criteria."""
    if not np.isfinite(centers).all() or np.ptp(centers[:, :, :3]) < 0.1:
        raise ValueError("Invalid color program centers")

    def different(first, second):
        return int(np.any(first != second, axis=2).sum())

    direct = rgb_codes(centers, encoding)
    nearest, toward_zero = attachment_codes(centers, encoding)
    target = rgb_codes(reference, encoding)
    device = np.rint(np.clip(native[:, :, :3], 0, 1) * 255)
    return dict(pixels=int(direct.shape[0] * direct.shape[1]),
                nativeVsCenters=different(device, direct),
                nativeVsNearest=different(device, nearest),
                nativeVsTowardZero=different(device, toward_zero),
                eeveeVsCenters=different(target, direct),
                eeveeVsNearest=different(target, nearest),
                eeveeVsTowardZero=different(target, toward_zero),
                referenceHalfExact=bool(np.array_equal(reference, reference.astype(np.float16))))


def signal_grid(cases, scene, schema, backend, family, prefix=None, *, labels=None):
    """Verify the reachable graph and sampling budget at all four inclined poses."""
    if labels is None:
        labels = [f"{prefix}-{seed}" for seed in range(64)]
    cosines = (0.39, 0.58, 0.75, 0.92)
    if (len(cases) != len(labels) * len(cosines) or len(scene["materials"]) != len(cases)
            or not scene["ortho"] or scene["bounces"] or scene["denoise"]
            or scene["samples"] != (1 if backend == "EEVEE" else 128)):
        raise ValueError(f"Incomplete {family} grid or incorrect reference settings")
    graphs = {}
    for index, case in enumerate(cases):
        row, col = divmod(index, 16)
        seed = 16 * (row // 4) + col
        cosine = cosines[row % 4]
        if (case["node"] != family or case["socket"] != labels[seed] or
                not np.allclose(case["point"], [np.sqrt(1 - cosine**2), 0, cosine])):
            raise ValueError(f"Incorrect {family} graph or pose at tile {index}")
        graph = scene["graphs"][scene["materials"][index]["graph"]]
        if seed in graphs:
            if graph != graphs[seed]:
                raise ValueError(f"{family} graph {seed} changed between orientations")
            continue
        graphs[seed] = graph

        # Follow only reachable producers and reject dead catalog entries.
        reachable = {len(graph) - 1}
        for target in reversed(range(len(graph))):
            if target not in reachable:
                raise ValueError(f"Unused node {target} in {family} graph {seed}")
            for source, socket in graph[target]["links"].values():
                if not 0 <= source < target or socket not in schema[graph[source]["type"]]["outputs"]:
                    raise ValueError(f"Invalid source for {family} graph {seed}, node {target}")
                reachable.add(source)
    return labels, graphs


def validate_curve_knots(points, curve, seed):
    """Require three true bends between samples in both mapping domains."""
    knots = np.asarray(list(points.values()), dtype=np.float64)
    if (knots.shape != (len(points), 5, 2) or not np.isfinite(knots).all() or
            np.any(np.diff(knots[:, :, 0], axis=1) <= 0)):
        raise ValueError(f"Invalid {curve} control points in graph {seed}")
    x, y = knots[:, :, 0], knots[:, :, 1]
    slopes = np.diff(y, axis=1) / np.diff(x, axis=1)
    if np.any(np.abs(np.diff(slopes, axis=1)) < 1e-3) or np.any(slopes[:, [0, -1]] == 0):
        raise ValueError(f"Missing {curve} bend or extrapolation slope in graph {seed}")

    # Each channel starts and ends independently. The three profiles test a
    # narrow interval, a left extension and an extension at both ends.
    minimum = -1 if curve == "vectorCurve" else 0
    profile = seed // 3 % 3
    left, right = x[:, :1], x[:, -1:]
    if (np.unique(left).size != len(points) or np.unique(right).size != len(points) or
            not np.all(left > 0 if profile == 0 else left < minimum) or
            not np.all(right > 1 if profile == 2 else right < 1)):
        raise ValueError(f"Incorrect {curve} domains in graph {seed}")

    # EEVEE expands the initial domain per channel. Cycles rebakes all active
    # channels over the union of their authored intervals.
    for lo, hi in ((np.minimum(left, minimum), np.maximum(right, 1)), (left.min(), right.max())):
        indices = (x[:, 1:-1] - lo) * 256 / (hi - lo)
        if np.any(np.abs(indices - np.rint(indices)) < 1e-3):
            raise ValueError(f"Unexpected aligned {curve} knot in graph {seed}")


def validate_curve_handles(record, curve, seed):
    """Check knot locations and the complete per-channel handle and extension schedule."""
    domain = seed // 3 % 3
    profile = ("AUTO", "AUTO_CLAMPED", "MIXED")[seed // 9 % 3]
    horizontal = bool(seed // 3 % 2)
    minimum = -1 if curve == "vectorCurve" else 0
    lower = (0.091, minimum - 0.173, minimum - 0.239)[domain]
    upper = (0.674, 0.811, 1.153)[domain]
    expected = {}
    for channel, points in record["curves"].items():
        # Reconstruct the original five positions independently of the packet.
        # Allow only the rounding of a few float32 additions and products.
        lane = int(channel)
        variant = (lane + seed // 9) % 4
        bend = 0.475 if variant % 2 else 0.297
        if seed >= 27:
            bend = 0.174 if variant % 2 else 0.154
        knots = np.array([[lower, 0.9 * lower + 0.05], [0.204, 0.254], [0.3744, bend],
                          [0.5426, 0.547], [upper, 0.9 * upper + 0.05]]) + 0.011 * variant
        if lane == 3:
            knots[:, 1] = 1.19 * knots[:, 1] + 0.013
        if not np.allclose(points, knots, rtol=0, atol=3e-7):
            raise ValueError(f"Changed {curve} channel {channel} knots in graph {seed}")

        if profile != "MIXED":
            expected[channel] = [profile] * 5
        elif lane != 1 or not (seed // 27 % 2):
            # The second mixed block leaves one all-vector lane implicit.
            types = ("VECTOR", "AUTO", "AUTO_CLAMPED")
            expected[channel] = [types[(index + lane + domain) % 3] for index in range(5)]

    if record.get("curveHandles") != expected:
        raise ValueError(f"Incorrect {curve} handles in graph {seed}")
    if ((horizontal and record.get("curveExtension") != "HORIZONTAL") or
            (not horizontal and "curveExtension" in record)):
        raise ValueError(f"Incorrect {curve} extension in graph {seed}")
    return curve, domain, profile, horizontal


def color_programs(cases, scene, schema, backend):
    """Verify the live coordinate, curve and color paths before Blender renders them."""
    family = cases[0]["node"]
    prefix = {"colorProgram": "color", "curveProgram": "curve", "curveHandleProgram": "handle"}[family]
    off_grid = family != "colorProgram"
    handle_program = family == "curveHandleProgram"
    handle_coverage = set()
    labels, graphs = signal_grid(cases, scene, schema, backend, family, prefix)
    rotations = set()
    properties = {"mapping": "transform", "gradient": "shape", "mixColor": "mode"}
    observed = {kind: set() for kind in properties}
    interpolation = set()
    curve_types = ("vectorCurve", "floatCurve", "colorCurve")
    required = {"output", "emission", "mixColor", "gamma", "hueSaturation", "colorRamp",
                "gradient", "vectorRotate", "mapping", "normal", "geometry", "uvMap", "lightPath"}
    for seed, graph in graphs.items():
        nodes = {node["type"]: node for node in graph}
        curve = curve_types[seed % 3]
        if (graph[-1]["type"] != "output" or not required.issubset(nodes) or
                set(curve_types).intersection(nodes) != {curve} or "checker" in nodes):
            raise ValueError(f"Missing color branch or wrong curve domain in graph {seed}")

        def producer(kind, port):
            source, socket = nodes[kind]["links"][port]
            return graph[source]["type"], socket

        # The color gradient output crosses a color-to-float socket. The
        # opposite order of the two nonlinear stages must survive export.
        first, second = ("gamma", "hueSaturation") if seed % 2 else ("hueSaturation", "gamma")
        gradient_target = ("floatCurve", "value") if curve == "floatCurve" else ("colorRamp", "factor")
        last = "colorCurve" if curve == "colorCurve" else second
        if (producer("output", "surface") != ("emission", "surface") or
                producer("emission", "color") != ("mixColor", "color") or
                producer("mixColor", "colorA") != (last, "color") or
                producer(first, "color") != ("colorRamp", "color") or
                producer(second, "color") != (first, "color") or
                producer(*gradient_target) != ("gradient", "color" if seed % 2 else "value") or
                producer("normal", "normal") != ("geometry", "normal") or
                producer("vectorRotate", "vector") != ("mapping", "vector") or
                producer("separate", "vector") != ("uvMap", "uv")):
            raise ValueError(f"Changed signal or color conversion in graph {seed}")
        channels = {"vectorCurve": "012", "floatCurve": "0", "colorCurve": "0123"}[curve]
        points = nodes[curve].get("curves", {})
        if set(points) != set(channels):
            raise ValueError(f"Missing {curve} control points in graph {seed}")
        if not handle_program and {"curveHandles", "curveExtension"}.intersection(nodes[curve]):
            raise ValueError(f"Unexpected {curve} handles or extension in graph {seed}")
        if off_grid:
            if ((curve == "vectorCurve" and producer("gradient", "vector") != (curve, "vector")) or
                    (curve == "floatCurve" and producer("colorRamp", "factor") != (curve, "value")) or
                    (curve == "colorCurve" and producer(curve, "color") != (second, "color"))):
                raise ValueError(f"Incorrect {curve} signal path in graph {seed}")
            validate_curve_knots(points, curve, seed)
            if handle_program:
                handle_coverage.add(validate_curve_handles(nodes[curve], curve, seed))
        elif any(len(points[c]) != (2 if c == "3" else 3) for c in channels):
            raise ValueError(f"Incorrect {curve} control point count in graph {seed}")
        for kind, key in properties.items():
            observed[kind].add(nodes[kind]["properties"][key])
        rotation = nodes["vectorRotate"]["properties"]
        rotations.add((rotation["rotationType"], rotation["invert"]))
        interpolation.add(nodes["colorRamp"]["properties"]["interpolation"])
    if handle_program:
        expected = {(curve, domain, profile, horizontal) for curve in curve_types
                    for domain in range(3) for profile in ("AUTO", "AUTO_CLAMPED", "MIXED")
                    for horizontal in (True, False)}
        if handle_coverage != expected:
            raise ValueError(f"Missing curve handle configurations {expected - handle_coverage}")
    for kind, key in properties.items():
        if observed[kind] != set(schema[kind]["properties"][key]):
            raise ValueError(f"Incomplete {kind} coverage in color programs")
    modes = schema["vectorRotate"]["properties"]["rotationType"]
    if rotations != {(mode, reverse) for mode in modes for reverse in (True, False)} or \
            interpolation != {"LINEAR", "SMOOTH"}:
        raise ValueError("Incomplete rotation or interpolation coverage in color programs")
    return labels


def texel_control(root, scene, cases, size, worker, delta, threshold):
    """Repeat the same 128 camera rays through a coded point sampler on the original meshes."""
    width, height = scene["size"]
    world = bpy.context.scene
    texels = np.ones((2, 4, 4), np.float32)
    for i in range(8):
        texels[i // 4, i % 4, :3] = [(i >> j) & 1 for j in range(3)]
    mat = worker["material"]()
    tree = mat.node_tree
    sampler = tree.nodes.new("ShaderNodeTexImage")
    sampler.image = worker["image"](texels)
    sampler.interpolation = "Closest"
    sampler.extension = "REPEAT"
    tree.links.new(tree.nodes.new("ShaderNodeUVMap").outputs[0], sampler.inputs["Vector"])
    glow = tree.nodes.new("ShaderNodeEmission")
    tree.links.new(sampler.outputs["Color"], glow.inputs["Color"])
    tree.links.new(glow.outputs[0], tree.nodes.new("ShaderNodeOutputMaterial").inputs["Surface"])
    for obj in world.objects:
        if obj.type == "MESH":
            obj.data.materials[0] = mat
    worker["capture"](world, scene, root / "texel-reference")
    frames = [np.fromfile(root / f"texel-{name}.bin", "<f4").reshape(height, width, 4)
              for name in ("native", "reference")]
    if not np.isfinite(frames).all() or any(np.ptp(frame[:, :, :3]) < 0.9 for frame in frames):
        raise ValueError("Invalid texel marker frame")
    samples = scene["samples"]
    difference = np.rint(np.abs(frames[0] - frames[1]) * samples).astype(int)
    changed = difference.max(axis=2) > 0
    failed = delta.max(axis=2) > threshold
    nearest = np.zeros_like(changed)
    for case in cases:
        x, y = case["x"], case["y"]
        if not (int(case["socket"].split("-")[1]) & 8):
            nearest[y:y + size, x:x + size] = True
        i, j = case["worstPixel"]
        case["texelDelta"] = difference[j, i, :3].tolist()
    return dict(samples=samples, nearestPixels=int(nearest.sum()),
                changedTexelPixels=int((changed & nearest).sum()),
                coincidentFailures=int((failed & changed & nearest).sum()),
                otherFailures=int((failed & ~(changed & nearest)).sum()),
                maxCountDifference=int(difference[nearest].max()))


def lookup_control(root, scene, cases, size, worker, delta, threshold):
    """Replay both image sockets and classify strict failures by observed RGB differences."""
    width, height = scene["size"]
    world = bpy.context.scene
    materials = {obj.data.materials[0] for obj in world.objects if obj.type == "MESH"}
    # Select the two image sockets before any temporary wiring. The lit
    # fixture also routes the second image to its Glossy BSDF, so searching
    # for an arbitrary texture socket would not establish lookup order.
    outputs = []
    for material in materials:
        tree = material.node_tree
        blend, = (node for node in tree.nodes if node.bl_idname == "ShaderNodeMixRGB"
                  and all(node.inputs[i].is_linked and
                          node.inputs[i].links[0].from_node.bl_idname == "ShaderNodeTexImage"
                          for i in (1, 2)))
        colors = [blend.inputs[i].links[0].from_socket for i in (1, 2)]
        target, = (node.inputs["Surface"] for node in tree.nodes
                   if node.bl_idname == "ShaderNodeOutputMaterial" and node.is_active_output)
        source = target.links[0].from_socket
        expected = "ShaderNodeMixShader" if cases[0]["node"] == "imageLit" else "ShaderNodeEmission"
        if (source.node.bl_idname != expected or any(port.name != "Color" for port in colors)
                or colors[0].node == colors[1].node):
            raise ValueError("Expected the original surface and two separate image color inputs")
        outputs.append((tree, target, source, colors))

    nearest = np.zeros((height, width), dtype=bool)
    for case in cases:
        if not (int(case["socket"].split("-")[1]) & 8):
            x, y = case["x"], case["y"]
            nearest[y:y + size, x:x + size] = True

    def replay(stage, index):
        """Return changes in summed point-sampled palette units, not ray counts."""
        for tree, emission, colors in probes:
            if not tree.links.new(colors[index], emission.inputs["Color"]).is_valid:
                raise ValueError("Could not connect the selected lookup to the diagnostic output")
        worker["capture"](world, scene, root / f"{stage}-reference")
        frames = [np.fromfile(root / f"{stage}-{name}.bin", "<f4").reshape(height, width, 4)
                  for name in ("native", "reference")]
        if not np.isfinite(frames).all() or any(np.ptp(frame[nearest, :3]) < 0.1 for frame in frames):
            raise ValueError(f"Invalid {stage} image lookup control")
        # Every point-filtered texel lies on a 1/16 grid. Interpolated colors
        # have no such quantum and remain available in the two raw frames.
        units = (frames[0][:, :, :3] - frames[1][:, :, :3]) * (16 * scene["samples"])
        difference = np.rint(units).astype(int)
        for case in cases:
            x, y = case["worstPixel"]
            if nearest[y, x]:
                case[f"{stage}LookupDelta"] = difference[y, x].tolist()
        return nearest & np.any(difference != 0, axis=2)

    # Keep the native ray sequence and all upstream image links intact.
    # Temporary emissions bypass both scattering and the final color blend.
    probes = []
    try:
        for tree, target, _, colors in outputs:
            emission = tree.nodes.new("ShaderNodeEmission")
            probes.append((tree, emission, colors))
            emission.inputs["Strength"].default_value = 1.0
            if not tree.links.new(emission.outputs[0], target).is_valid:
                raise ValueError("Could not replace the surface for the lookup replay")
        first = replay("first", 0)
        second = replay("second", 1)
    finally:
        for tree, emission, _ in probes:
            tree.nodes.remove(emission)
        for tree, target, source, _ in outputs:
            if not tree.links.new(source, target).is_valid:
                raise ValueError("Could not restore the original surface after the lookup replay")
    # Re-evaluate the original material with the face direction instead of
    # interpolated vertex normals. These planes have no authored curvature.
    # This control never replaces the smooth-normal reference or its score.
    overrides = []
    try:
        for tree, _, _, _ in outputs:
            normal, = (node for node in tree.nodes if node.bl_idname == "ShaderNodeNormal")
            target = normal.inputs["Normal"]
            source = target.links[0].from_socket
            if source.node.bl_idname != "ShaderNodeNewGeometry" or source.name != "Normal":
                raise ValueError("Expected the smooth geometry normal before the UV phase")
            overrides.append((tree, source, target))
            if not tree.links.new(source.node.outputs["True Normal"], target).is_valid:
                raise ValueError("Failed to bind the face normal for the UV control")
        worker["capture"](world, scene, root / "geometric")
        if cases[0]["node"] == "imageLit":
            # Cross the coordinate-only normal override with shadow visibility.
            # A panel edge can affect one sample even when both lookups agree.
            visibility = [(obj, obj.visible_shadow) for obj in world.objects if obj.type == "MESH"]
            try:
                for obj, _ in visibility:
                    obj.visible_shadow = False
                worker["capture"](world, scene, root / "uvShadowless")
            finally:
                for obj, state in visibility:
                    obj.visible_shadow = state
    finally:
        for tree, source, target in overrides:
            tree.links.new(source, target)
    shape = (height, width, 4)
    native = np.fromfile(root / "native.bin", "<f4").reshape(shape)
    face = np.fromfile(root / "geometric.bin", "<f4").reshape(shape)
    if not np.isfinite(face).all() or np.ptp(face[..., :3]) < 0.1:
        raise ValueError("Nonfinite or empty UV face-normal control")
    error = np.abs(face - native)
    different = error.max(axis=2) > threshold
    failed = delta.max(axis=2) > threshold
    for case in cases:
        x, y = case["x"], case["y"]
        # Keep the separate all-flat mesh diagnostic intact on illuminated graphs.
        case["uvFaceMaximum"] = float(error[y:y + size, x:x + size].max())
    return dict(samples=scene["samples"], nearestPixels=int(nearest.sum()),
                faceNormalFailures=int(different.sum()), faceNormalMaximum=float(error.max()),
                resolvedWithFaceNormals=int((failed & ~different).sum()),
                introducedWithFaceNormals=int((~failed & different).sum()),
                firstChangedPixels=int(first.sum()), secondChangedPixels=int(second.sum()),
                failedFirstOnly=int((failed & first & ~second).sum()),
                failedSecondOnly=int((failed & second & ~first).sum()),
                failedBoth=int((failed & first & second).sum()),
                unexplainedFailures=int((failed & ~(first | second)).sum()))


def verify_dependent_image(graph, nodes, sampled, seed, first, second, lit):
    """Require two separate lookups and verify the reachable coordinate and alpha edges."""
    if [graph[i]["image"] for i in sampled] != [first, second]:
        raise ValueError(f"Incorrect dependent image views for seed {seed}")
    a, b = sampled
    first_uv, second_uv = [graph[i]["links"]["vector"][0] for i in sampled]
    if first_uv == second_uv or any(graph[i]["type"] != "combine" for i in (first_uv, second_uv)):
        raise ValueError(f"Missing computed coordinates for seed {seed}")

    def upstream(index):
        edges = set()
        pending = [index]
        while pending:
            for source, port in graph[pending.pop()]["links"].values():
                if (source, port) not in edges:
                    edges.add((source, port))
                    pending.append(source)
        return edges

    inputs = {graph[i]["type"] for i, _ in upstream(first_uv)}
    alpha_axis = "x" if seed & 16 else "y"
    driven = graph[second_uv]["links"][alpha_axis][0]
    mix = nodes["mixColor"]
    mode = ("MIX", "MULTIPLY", "SCREEN", "OVERLAY")[seed >> 4]
    if (not {"geometry", "lightPath", "normal", "uvMap"}.issubset(inputs)
            or (a, "alpha") not in upstream(driven)
            or mix["links"]["colorA"] != [a, "color"] or mix["links"]["colorB"] != [b, "color"]
            or mix["links"]["factor"] != [b, "alpha"] or mix["properties"]["mode"] != mode
            or (not lit and graph[nodes["emission"]["links"]["color"][0]] is not mix)):
        raise ValueError(f"Broken dependent UV or RGBA wiring in graph {seed}")
    if not lit:
        return

    def width_matches(lobe, image, scale, offset):
        width = graph[lobe["links"]["roughness"][0]]
        return (width["type"] == "math" and width["properties"]["operation"] == "MULTIPLY_ADD"
                and width["links"]["value"] == [image, "alpha"]
                and width["inputs"] == {"b": scale, "c": offset})

    blend = nodes["mixSurface"]
    substrate = graph[blend["links"]["first"][0]]
    glossy = graph[blend["links"]["second"][0]]
    color = "baseColor" if seed & 32 else "color"
    if (graph[graph[-1]["links"]["surface"][0]] is not blend
            or blend["links"]["factor"] != [b, "alpha"]
            or substrate["type"] != ("principled" if seed & 32 else "diffuse")
            or graph[substrate["links"][color][0]] is not mix
            or (seed & 32 and substrate["links"]["metalness"] != [a, "alpha"])
            or glossy["type"] != "glossy" or glossy["links"]["color"] != [b, "color"]
            or not width_matches(substrate, a, 0.75, 0.125)
            or not width_matches(glossy, b, 0.5, 0.3125)):
        raise ValueError(f"Broken texture-driven scattering in graph {seed}")


def image_signals(root, cases, scene, schema, backend, size):
    """Check sampler identity, independent alpha and the exported nonlinear paths."""
    lit = cases[0]["node"] == "imageLit"
    dependent = lit or cases[0]["socket"].startswith("lookup-")
    prefix = "lit" if lit else "lookup" if dependent else "image"
    labels, graphs = signal_grid(cases, scene, schema, backend, cases[0]["node"], prefix)
    if lit and (len(scene["lights"]) != 1 or scene["lights"][0]["position"] != [0, 0, 1]
                or scene["lights"][0]["distance"] >= 0 or scene["lights"][0]["area"]
                or scene["lights"][0]["energy"] != [2, 2, 2] or scene["environment"]):
        raise ValueError("Lit lookups require a single camera-aligned sun")
    images = scene["images"]
    if size != 8 or len(images) != 4:
        raise ValueError("Expected four shared images on eight-pixel tiles")
    for info in images:
        if ((info["width"], info["height"]) != (4, 2) or not info["half"] or info["srgb"]
                or info["channel"] or info["wrap"] != 1 or info["uv"] != [1, 0, 0, 0, 1, 0]):
            raise ValueError("Unexpected sampled image format or coordinate transform")

    # Image payloads close the reference packet. Inspect the actual pixels so an
    # accidental alias cannot turn a two-image check into two reads of one field.
    with (root / "scene.bin").open("rb") as stream:
        stream.seek(-len(images) * 4 * 2 * 4 * 2, 2)
        pixels = np.fromfile(stream, "<f2").reshape(len(images), 2, 4, 4)
    if not np.isfinite(pixels).all() or np.any(np.ptp(pixels[..., 3], axis=(1, 2)) == 0):
        raise ValueError("Image audit requires finite RGBA and varying alpha")
    if dependent and np.any(pixels * 16 != np.rint(pixels * 16)):
        raise ValueError("Dependent image controls require palette values on the 1/16 grid")
    sources = {}
    for index, info in enumerate(images):
        first = pixels[index, 0, 0]
        sources[bool(info["linear"]), first[2] > first[0]] = index
    if len(sources) != 4 or any(not np.array_equal(pixels[sources[False, cool]],
                                                   pixels[sources[True, cool]])
                                for cool in (False, True)):
        raise ValueError("Both palettes must have point and linear views")

    required = {"output", "emission", "image", "uvMap", "separate", "lightPath", "normal",
                "geometry", "gamma", "hueSaturation", "colorCurve", "mixColor",
                "separateColor", "combineColor"}
    if dependent:
        required = {"output", "emission", "image", "uvMap", "separate", "lightPath", "normal",
                    "geometry", "mixColor", "math", "combine"}
    if lit:
        required = (required - {"emission"}) | {"glossy", "mixSurface"}
    for seed, graph in graphs.items():
        nodes = {node["type"]: node for node in graph}
        if not required.issubset(nodes) or graph[-1]["type"] != "output":
            raise ValueError(f"Missing animated image branch in graph {seed}")
        linear, cool = bool(seed & 8), bool(seed & 4)
        first = sources[linear, cool]
        second = sources[linear, not cool] if seed & 2 else first
        sampled = [i for i, node in enumerate(graph) if node["type"] == "image"]
        if dependent:
            verify_dependent_image(graph, nodes, sampled, seed, first, second, lit)
            continue
        if sorted(graph[i]["image"] for i in sampled) != sorted({first, second}):
            raise ValueError(f"Wrong image bindings for seed {seed}")
        uv = nodes["separate"]["links"]["vector"]
        if graph[uv[0]]["type"] != "uvMap" or uv[1] != "uv":
            raise ValueError(f"Missing UV arithmetic in graph {seed}")
        for i in sampled:
            ports = {port for node in graph for source, port in node["links"].values() if source == i}
            if ports != {"alpha", "color"} or graph[i]["links"]["vector"] != uv:
                raise ValueError(f"Image {i} lost alpha, color or shared UV in graph {seed}")

        def source(kind, port):
            return graph[nodes[kind]["links"][port][0]]

        early, late = ("gamma", "hueSaturation") if seed & 1 else ("hueSaturation", "gamma")
        mode = ("MIX", "MULTIPLY", "SCREEN", "OVERLAY")[seed >> 4]
        if (source(early, "color")["image"] != first or source(late, "color")["type"] != early
                or source("separateColor", "color")["image"] != second
                or source("colorCurve", "color")["type"] != late
                or len(nodes["colorCurve"].get("curves", {}).get("3", [])) != 3
                or source("normal", "normal")["type"] != "geometry"
                or source("mixColor", "colorA")["type"] != "colorCurve"
                or source("mixColor", "colorB")["type"] != "combineColor"
                or nodes["mixColor"]["properties"]["mode"] != mode
                or source("emission", "color")["type"] != "mixColor"):
            raise ValueError(f"Incorrect sampled image composition for seed {seed}")
    return labels


def validate_pair(graph, case, number, operations, vectors):
    """Require a real dependency between the selected red and green channel operators."""
    scalar = operations[number % len(operations)]
    vector = vectors[number % len(vectors)]
    reverse = bool(number // 2 % 2)
    order = "vectorMath-math" if reverse else "math-vectorMath"
    if ((case["seed"], case["math"], case["vectorMath"], case["order"])
            != (number, scalar, vector, order)):
        raise ValueError(f"Seed {number} has inconsistent anchor metadata")

    def upstream(start):
        """Follow actual links only, rejecting invalid producer references."""
        pending, seen = [start], set()
        while pending:
            item = pending.pop()
            if item not in seen:
                if not 0 <= item < len(graph):
                    raise ValueError(f"Invalid link in seed {number}")
                seen.add(item)
                pending.extend(index for index, socket in graph[item]["links"].values())
        return seen

    def matches(source, kind, operation):
        """Find all instances of one operation contributing to a specific channel."""
        return {i for i in upstream(source) if graph[i]["type"] == kind
                and graph[i]["properties"]["operation"] == operation}

    surface = graph[-1]["links"]["surface"][0]
    mix = graph[surface]["links"]["color"][0]
    rgb = graph[graph[mix]["links"]["colorA"][0]]["links"]
    red = matches(rgb["red"][0], "math", scalar)
    green = matches(rgb["green"][0], "vectorMath", vector)
    source, sink = (green, red) if reverse else (red, green)
    if not any(upstream(node) & source for node in sink):
        raise ValueError(f"Seed {number} lost the connection between {scalar} and {vector}")
    if not {"geometry", "uvMap"} <= {graph[i]["type"] for i in upstream(surface)}:
        raise ValueError(f"Seed {number} lost its normal or UV signal")


def photometric_programs(cases, scene, schema, backend):
    """Verify that the exported directions and gain remain live in the reference graphs."""
    labels = ["measured", "axial", "cutoff", "gain", "opposite", "quadrant", "seam",
              "scaled", "projection", "square", "mixed", "shared", "textured", "dependent",
              "swapped", "restored"]
    _, graphs = signal_grid(cases, scene, schema, backend, "iesDirection", labels=labels)
    profiles = set()
    for seed, graph in graphs.items():
        beams = [n for n in graph if n["type"] == "iesTexture"]
        if not beams or not any(n["type"] == "geometry" for n in graph):
            raise ValueError(f"Missing measured beam or angular input in {labels[seed]}")
        for node in beams:
            profiles.add(node["photometry"])
            if "vector" not in node["links"]:
                raise ValueError("IES direction was folded before export")
        if seed in (12, 13) and not any(n["type"] == "image" for n in graph):
            raise ValueError("Missing dependent image lookup")
    if len(profiles) != 3 or graphs[0] != graphs[15] or graphs[1] != graphs[14]:
        raise ValueError("Profile swap did not preserve the original immutable graph")
    return labels


def photometric_control(root, worker, cases, size, native, data):
    """Keep the EEVEE result and separately measure the original profiles with Cycles."""
    with tempfile.TemporaryDirectory(dir=root) as folder:
        directory = Path(folder)
        for name in ("scene.json", "scene.bin"):
            shutil.copyfile(root / name, directory / name)
        worker["render"](directory, "CPU")
        shutil.copyfile(directory / "frame.bin", root / "photometry.bin")
    frame = np.fromfile(root / "photometry.bin", "<f4").reshape(native.shape).astype(np.float64)
    if not np.isfinite(frame).all() or np.ptp(frame[:, :, :3]) < 0.1:
        raise ValueError("Missing photometric signal in the Cycles control")
    for linear in ([False, True] if data.get("linearReadback") else [False]):
        reference = frame.copy()
        actual = native
        if linear:
            actual = np.fromfile(root / "linear.bin", "<f4").reshape(native.shape).astype(np.float64)
        elif data["encoding"] == "sRGB":
            rgb = np.maximum(reference[:, :, :3], 0)
            reference[:, :, :3] = np.where(rgb <= 0.0031308, 12.92 * rgb,
                                           1.055 * np.power(rgb, 1 / 2.4) - 0.055)
        codes = np.abs(np.rint(actual * 255) - np.rint(np.clip(reference, 0, 1) * 255))
        key = "linearPhotometry" if linear else "photometry"
        stats = control_delta(cases, size, 0, codes / 255, key + "Maximum")
        stats["failedPixels"] = int(np.count_nonzero(codes.max(axis=2)))
        # Keep every original code mismatch in the acceptance result. Test whether
        # an intermediate half-float store alone could explain the remaining pixels.
        nearest, toward_zero = attachment_codes(frame, "linear" if linear else data["encoding"])
        rgb = np.rint(actual[:, :, :3] * 255)
        stats["nearestHalfPixels"] = int(np.any(rgb != nearest, axis=2).sum())
        stats["truncatedHalfPixels"] = int(np.any(rgb != toward_zero, axis=2).sum())
        data[key + "Control"] = stats
        print("Cycles", key, stats, flush=True)


def compare(root, backend, *, paired_reference=None):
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
    randomized = bool(cases) and cases[0]["node"] == "random"
    paired = randomized and "seed" in cases[0]
    if randomized:
        start = cases[0]["seed"] if paired else 0
        if paired and (start not in range(0, 2560, 128) or scene["samples"] != 1
                       or scene["bounces"] or scene["denoise"] or size != 8):
            raise ValueError("Invalid random pair batch or sampling budget")
        vectors = schema["vectorMath"]["properties"]["operation"]
        labels = [f"random{start + i}" for i in range(128)]
        cosines = [0.39, 0.58, 0.75, 0.92]
        if len(cases) != 512 or len(scene["materials"]) != len(cases):
            raise ValueError("Incomplete random graph audit")
        graphs = {}
        for i, case in enumerate(cases):
            seed = 16 * (i // 64) + i % 16
            if (case["node"] != "random" or case["socket"] != labels[seed] or
                    not np.isclose(case["point"][2], cosines[(i // 16) % 4])):
                raise ValueError("Random graph pose or seed mismatch")
            graph = scene["graphs"][scene["materials"][i]["graph"]]
            if graphs.setdefault(seed, graph) != graph:
                raise ValueError(f"Seed {seed} changed topology between poses")
            if paired:
                validate_pair(graph, case, start + seed, operations, vectors)
            elif any(n["type"] == "uvMap" for n in graph) != bool(seed % 2):
                raise ValueError(f"Seed {seed} lost its coordinate input")
        for family in ("math", "vectorMath"):
            observed = {n["properties"]["operation"] for g in graphs.values() for n in g
                        if n["type"] == family}
            if observed != set(schema[family]["properties"]["operation"]):
                raise ValueError(f"Incomplete {family} coverage in generated materials")
    color_program = bool(cases) and cases[0]["node"] in ("colorProgram", "curveProgram", "curveHandleProgram")
    photometry = bool(cases) and cases[0]["node"] == "iesDirection"
    if photometry:
        labels = photometric_programs(cases, scene, schema, backend)
    if color_program:
        labels = color_programs(cases, scene, schema, backend)
    image_signal = bool(cases) and cases[0]["node"] == "imageSignal"
    lit_image = bool(cases) and cases[0]["node"] == "imageLit"
    if image_signal or lit_image:
        labels = image_signals(root, cases, scene, schema, backend, size)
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
    transmitting = bool(cases) and cases[0]["node"] == "transmissionWidth"
    roughness = transmitting or (bool(cases) and cases[0]["node"] == "roughness")
    if roughness:
        labels = ["smooth", "rough", "camera", "normal", "opposite", "shared", "alpha", "red",
                  "alphaPath", "twoImages", "clamp", "redNormal", "sameImage", "tinted",
                  "layer", "restored"]
        if transmitting:
            labels[11:14] = ["fixedMetal", "normalMetal", "texturedMetal"]
        _, graphs = signal_grid(cases, scene, schema, backend, cases[0]["node"], labels=labels)
        if transmitting:
            backlit = cases[0].get("backlit", False)
            if (len(scene["lights"]) != 1 + int(backlit) or
                    any(t.get("backlit", False) != backlit for t in cases)):
                raise ValueError("Incomplete transmission lighting controls")
            for seed, graph in graphs.items():
                leaf, = (node for node in graph if node["type"] == "principled")
                if leaf["inputs"].get("transmission") != 0.375:
                    raise ValueError("Missing partial transmission on a Principled leaf")
                if backlit and (leaf["inputs"].get("specularTint") != [0.875, 0.5, 0.25, 1.0]
                                or leaf["inputs"].get("specular") != 0.25):
                    raise ValueError("Missing independent glass tint and specular level")
                if ("metalness" in leaf["links"]) != (seed in (12, 13, 14)):
                    raise ValueError("Missing live metallic branch or stale metal connection")
        if graphs[0] != graphs[15] or not {"roughness", "diffuseRoughness"} <= set(
                graphs[9][-2]["links"]):
            raise ValueError("Missing restoration or independent Principled links")
        if len({n["image"] for n in graphs[9] if n["type"] == "image"}) != 2:
            raise ValueError("Both independent texture sources are required")
        if backend == "EEVEE":
            timing = data["forward"]
            if (timing["editFrames"], timing["poolSwaps"], timing["rebuilds"]) != (60, 15, 0):
                raise ValueError("Incomplete roughness edits or unexpected pipeline rebuild")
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
    glass = bool(cases) and cases[0]["node"] == "glass"
    refraction = glass or (bool(cases) and cases[0]["node"] == "refraction")
    oblique = refraction and cases[0].get("oblique", False)
    if refraction:
        labels = ["beckmann", "ggx", "lowIor", "highIor", "clear", "unit", "external", "tint",
                  "gain", "pathRoughness", "mask", "layer", "sum", "group", "replaced", "restored"]
        varying = cases[0].get("varying", False)
        if varying:
            labels = ["literal", "pathIndex", "edit", "reciprocal", "pathBoth", "ggxBoth", "mapIndex",
                      "mapWidth", "mapBoth", "mapPath", "uvRamp", "linkedGroup", "mixIndex",
                      "sumIndices", "twoMaps", "restoreIndex"]
        slopes = (0.125, -0.25, 0.5, -0.75) if oblique else (0,) * 4
        fan = cases[0].get("fan", False)
        if fan and (oblique or not varying or scene["faces"] != 256 or scene["vertices"] != 320):
            raise ValueError("The four-triangle control must preserve the planar signal grid")
        if len(cases) != 64 or (oblique and not varying):
            raise ValueError("Unexpected refraction probes")
        side = 1 if glass and scene["lights"][0]["position"][2] > 0 else -1
        if glass:
            modes = {node.get("properties", {}).get("distribution", "MULTI_GGX")
                     for graph in scene["graphs"] for node in graph if node["type"] == "glass"}
            if modes != {"MULTI_GGX", "BECKMANN", "GGX"} or not varying:
                raise ValueError("Expected all three glass distributions and connected inputs")
        if any(t["node"] != cases[0]["node"] or t.get("varying", False) != varying or
               t.get("oblique", False) != oblique or t.get("fan", False) != fan or
               not np.allclose(t["point"], [0.58 + 0.07 * (i // 16), slopes[i // 16], side])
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
    holdout = bool(cases) and cases[0]["node"] == "holdout"
    if holdout:
        labels = ["full", "mix", "reverse", "nested", "shared", "saturated", "sum", "addLight",
                  "camera", "glossy", "checker", "tinted", "group", "edited", "rewired", "restored"]
        weights = (0.125, 0.25, 0.5, 0.75)
        lit = cases[0].get("lit", False)
        if len(scene["lights"]) != int(lit) or any(t.get("lit", False) != lit for t in cases):
            raise ValueError("Unexpected lighting in the holdout comparison")
        if len(cases) != 64 or scene["background"][3] != 0 or any(
                t["node"] != "holdout" or t["point"] != [weights[i // 16], 0, 1]
                for i, t in enumerate(cases)):
            raise ValueError("Expected four holdout weights with a transparent film")
        if not any(node["type"] == "holdout" for graph in scene["graphs"] for node in graph):
            raise ValueError("Missing holdout source nodes")
    glass_mix = bool(cases) and cases[0]["node"] == "glassMix"
    if glass_mix:
        shared = cases[0]["socket"].startswith("links-")
        family = "links" if shared else "glass"
        labels = [f"{family}-{i}" for i in range(64)]
        blends = set()
        slopes = [0.125, -0.25, 0.5, -0.75]
        if len(cases) != 256 or len(scene["materials"]) != len(cases):
            raise ValueError("Incomplete glass mixture comparison")
        graphs = {}
        for i, case in enumerate(cases):
            seed = 16 * (i // 64) + i % 16
            if (case["node"] != "glassMix" or case["socket"] != labels[seed] or
                    not np.allclose(case["point"], [seed, slopes[(i // 16) % 4], 1])):
                raise ValueError("Glass graph pose or seed mismatch")
            graph = scene["graphs"][scene["materials"][i]["graph"]]
            types = {n["type"] for n in graph}
            modes = [n["properties"]["distribution"] for n in graph if n["type"] == "glass"]
            expected = {"mixSurface", "addSurface", "checker", "lightPath", "uvMap",
                        "diffuse" if seed % 2 and not shared else "glossy"}
            if shared:
                expected.update(("separate", "separateColor", "mixColor",
                                 "fresnel" if seed % 2 else "layerWeight"))
                # Require both checker sockets and a single source for all UV reads.
                coords = [j for j, n in enumerate(graph) if n["type"] == "uvMap"]
                checkers = [j for j, n in enumerate(graph) if n["type"] == "checker"]
                blend = [n for n in graph if n["type"] == "mixColor"]
                if len(coords) != 1 or len(checkers) != 1 or len(blend) != 1:
                    raise ValueError("Expected one common UV, checker and color blend")
                checker = checkers[0]
                outputs = {socket for n in graph for j, socket in n["links"].values() if j == checker}
                if (outputs != {"color", "value"} or
                        any(n["links"].get("vector") != [coords[0], "uv"]
                            for n in graph if n["type"] in ("checker", "separate")) or
                        blend[0]["links"].get("colorA") != [checker, "color"] or
                        "factor" not in blend[0]["links"]):
                    raise ValueError("Shared UV, checker or weight connection changed")
                blends.add(blend[0]["properties"]["mode"])
            if (graphs.setdefault(seed, graph) != graph or not expected <= types or
                    len(modes) != 2 or len(set(modes)) != 2):
                raise ValueError(f"Glass graph {seed} changed wiring or lost a required branch")
        if shared and blends != set(schema["mixColor"]["properties"]["mode"]):
            raise ValueError("Shared glass atlas must exercise all Mix Color modes")
    scatter = bool(cases) and cases[0]["node"] == "scatter"
    if scatter:
        labels = [f"fiber-{i}" for i in range(64)]
        slopes = [0.0, 0.6, 1.25, 3.0]
        if len(cases) != 256 or len(scene["materials"]) != len(cases):
            raise ValueError("Incomplete scattering comparison")
        graphs = {}
        for i, case in enumerate(cases):
            seed = 16 * (i // 64) + i % 16
            if (case["node"] != "scatter" or case["socket"] != labels[seed] or
                    not np.allclose(case["point"], [seed, slopes[(i // 16) % 4], 1])):
                raise ValueError("Scattering graph pose or seed mismatch")
            graph = scene["graphs"][scene["materials"][i]["graph"]]
            types = {n["type"] for n in graph}
            supports = {n["properties"]["distribution"] for n in graph if n["type"] == "sheen"}
            if graphs.setdefault(seed, graph) != graph:
                raise ValueError(f"Scattering graph {seed} changed between orientations")
            if supports != {"ASHIKHMIN", "MICROFIBER"} or not {"mixSurface", "addSurface"} <= types:
                raise ValueError(f"Scattering graph {seed} lost a required branch")
            if ("checker" in types) != bool(seed % 2):
                raise ValueError(f"Scattering graph {seed} lost its spatial mask")
    sheen = bool(cases) and cases[0]["node"] == "sheen"
    if sheen:
        labels = ["default", "fiber", "velvet", "zero", "unit", "velvetZero", "velvetUnit",
                  "pattern", "fiberMap", "velvetMap", "pathSpread", "mix", "sum", "shared",
                  "group", "restored"]
        slopes = [0.0, 0.6, 1.25, 3.0]
        if len(cases) != 64 or any(t["node"] != "sheen" or t["socket"] != labels[i % 16] or
                not np.allclose(t["point"], [0.25 + 0.1875 * (i // 16), slopes[i // 16], 1])
                for i, t in enumerate(cases)):
            raise ValueError("Unexpected Sheen BSDF pose or shader")
        distributions = {n.get("properties", {}).get("distribution", "MICROFIBER")
                         for graph in scene["graphs"] for n in graph if n["type"] == "sheen"}
        if distributions != {"MICROFIBER", "ASHIKHMIN"}:
            raise ValueError("Both Sheen BSDF distributions are required")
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
    rows = 16 if scatter or glass_mix or color_program or image_signal or lit_image else 8 if transforms else 4 if sheen or toon or holdout or wire or named or tangent or vector_offset or displacement or is_closure or translucent or metallic or roughness or camera or geometry or attributes or color_layers or object_info or grouped or refraction else 32
    if photometry:
        rows = 4
    if size < 1 or (width, height) != (16 * size, rows * size) or len(cases) != 4 * len(labels):
        raise ValueError("Expected the complete material grid at four settings")
    worker = runpy.run_path(str(Path(__file__).with_name("reference") / "render.py"))
    if paired_reference is None:
        worker["render"](root, backend, high_quality_normals=high_quality)
    else:
        # Only reuse the current Blender process's render after matching every
        # input byte, including the camera, all geometry and the graph schedule.
        if not (paired or roughness or (backend == "CPU" and (randomized or color_program))):
            raise ValueError("Unexpected shared material reference")
        for name in ("scene.json", "scene.bin"):
            if (root / name).read_bytes() != (paired_reference / name).read_bytes():
                raise ValueError(f"Different {name} in {root.name}")
        # Native encoding, device counters and optional secondary readbacks
        # are independent of the Blender scene. Compare the entire tile schedule.
        other = json.loads((paired_reference / "programs.json").read_bytes())
        if other["tileSize"] != size or other["tiles"] != cases:
            raise ValueError(f"Different material probes in {root.name}")
        (root / "frame.bin").write_bytes((paired_reference / "frame.bin").read_bytes())
    native, reference = [np.fromfile(root / name, "<f4").reshape(height, width, 4).astype(np.float64)
                         for name in ("native.bin", "frame.bin")]
    if photometry and backend == "EEVEE":
        # An unsupported node can render black in EEVEE. Still compare every pixel
        # of that frame and require an independently rendered, nonempty Cycles control.
        photometric_control(root, worker, cases, size, native, data)
    if (not np.isfinite([native, reference]).all()
            or (np.ptp(reference[:, :, :3]) < 0.1 and not (photometry and backend == "EEVEE"))):
        raise ValueError("Nonfinite or empty material frame")
    if photometry:
        # These repeat cells are at different positions. A normalized interpolated
        # normal can vary by a few float ulps. The actual frame comparison below
        # still tests every sample against its own reference position.
        repeat_limit = 1e-6 if backend == "CPU" else 0
        for pixels in (native, reference):
            cells = pixels.reshape(4, size, 16, size, 4)
            if (np.max(np.abs(cells[:, :, 0] - cells[:, :, 15])) > repeat_limit
                    or np.max(np.abs(cells[:, :, 1] - cells[:, :, 14])) > repeat_limit):
                raise ValueError("Photometric restoration changed an equivalent material")
        if np.ptp(native[:, :, :3]) < 0.1:
            raise ValueError("Native photometry was unexpectedly constant")
    width_native, width_reference = native, reference
    if transmitting and backlit and backend == "CPU":
        if data.get("isolatedSuns") != 2 or paired_reference is not None:
            raise ValueError("Expected two native single-light captures and a fresh Blender scene")
        data["combinedLights"] = control_delta(
            cases, size, 1e-4, np.abs(native - reference), "combinedMaximum")
        print("Cycles simultaneous lights", data["combinedLights"], flush=True)
        width_reference = separated_suns(root, scene, worker["capture"], reference, "sun")
        width_native = np.zeros_like(native)
        width_native[:, :, 3] = native[:, :, 3]
        for index in range(2):
            layer = np.fromfile(root / f"native-sun-{index}.bin", "<f4").reshape(native.shape)
            if not np.array_equal(layer[:, :, 3], native[:, :, 3]) or layer[:, :, :3].max() <= 0:
                raise ValueError("Native light isolation changed coverage or erased the surface")
            width_native[:, :, :3] += layer[:, :, :3]
        data["isolatedLights"] = control_delta(
            cases, size, 1e-4, np.abs(width_native - width_reference), "isolatedMaximum")
        data["isolatedLights"].update(lights=2, samplesPerLight=scene["samples"])
        # A camera sample on the shared triangle edge can be occluded on
        # exit. This diagnostic keeps the original shadowed frame intact.
        panels = [obj for obj in bpy.context.scene.objects if obj.type == "MESH"]
        visibility = [obj.visible_shadow for obj in panels]
        try:
            for obj in panels:
                obj.visible_shadow = False
            unshadowed = separated_suns(root, scene, worker["capture"], reference, "unshadowed")
        finally:
            for obj, visible in zip(panels, visibility):
                obj.visible_shadow = visible
        data["unshadowedLights"] = control_delta(
            cases, size, 1e-4, np.abs(width_native - unshadowed), "unshadowedMaximum")
        y, x = np.indices((height, width))
        diagonal = (y % size + x % size) == size - 1
        changed = np.max(np.abs(unshadowed - width_reference), axis=2) > 1e-4
        data["shadowDelta"] = dict(onDiagonal=int(np.sum(changed & diagonal)),
                                   offDiagonal=int(np.sum(changed & ~diagonal)))
        print("Cycles isolated lights without shadows", data["unshadowedLights"],
              data["shadowDelta"], flush=True)
    if roughness:
        # A uniform image could match the reference while hiding a missing
        # connection. Require sensitivity to each active socket separately.
        for title, image in (("native", width_native), ("reference", width_reference)):
            panels = image.reshape(height, 16, size, 4)
            if transmitting and backend == "EEVEE":
                # Different screen positions have different closure ranks.
                # Compare the two ends of the response for the controls.
                # The strict reference comparison below still checks every
                # individual pixel at its actual screen position.
                blocks = panels.reshape(4, size, 16, size, 4)
                low = blocks.min(axis=(1, 3))
                high = blocks.max(axis=(1, 3))
                if np.any(low[:, 0, 0] == high[:, 0, 0]):
                    raise ValueError(f"Missing {title} diffuse/refraction selection")
                panels = np.stack((low, high), axis=1).reshape(8, 16, 1, 4)
            diffuse = np.abs(panels[:, 0] - panels[:, 1]).max()
            specular = np.abs(panels[:, 4] - panels[:, 5]).max()
            restored = np.abs(panels[:, 0] - panels[:, 15]).max()
            if (specular == 0 or (backend == "CPU") != (diffuse > 0)
                    or restored > (1e-4 if backend == "CPU" else 0)):
                raise ValueError(f"Incorrect {title} roughness response or stale publication")
            data[title + "Widths"] = dict(diffuse=float(diffuse), specular=float(specular),
                                           restored=float(restored))
            if transmitting:
                # At full precision the third normal has Z = 0.75, identical
                # to the uniform alloy. Blender's default vertex encoding shifts
                # the cosine before graph evaluation. The third control still
                # has to be the closest, with unchanged full-frame thresholds.
                metal = np.abs(panels[:, 11] - panels[:, 12]).reshape(4, -1).max(axis=1)
                packed = title == "reference" and backend == "EEVEE" and not high_quality
                if (metal[2] >= np.min(metal[[0, 1, 3]]) or
                        (not packed and metal[2] > (1e-4 if backend == "CPU" else 0))):
                    raise ValueError(f"Incorrect {title} metallic response in transmitting material")
                data[title + "Widths"]["metal"] = metal.tolist()
    # Blender exports straight EXR samples. The raster readbacks store
    # premultiplied RGBA in the chosen target transfer. Keep frame.bin
    # unchanged so the comparison can be reproduced from the raw files.
    premultiply = holdout and backend == "EEVEE"
    if holdout:
        data["alphaMode"] = "premultiplied" if premultiply else "straight"
    if premultiply:
        # At zero alpha the EXR stores unassociated additive energy untouched.
        alpha = reference[:, :, 3:]
        factor = np.where(alpha > 0, alpha, 1.0)
    if (color_program or image_signal) and backend == "EEVEE":
        centers = np.fromfile(root / "centers.bin", "<f4").reshape(reference.shape).astype(np.float64)
        data["colorPrecision"] = color_precision(centers, native, reference, data["encoding"])
    if data.get("linearReadback"):
        if backend != "EEVEE" or data["encoding"] != "sRGB":
            raise ValueError("Unexpected secondary linear frame")
        # Reuse the exact EEVEE radiance before either transfer or 8-bit quantization.
        linear = np.fromfile(root / "linear.bin", "<f4").reshape(reference.shape).astype(np.float64)
        if not np.isfinite(linear).all() or linear.min() < 0 or linear.max() > 1:
            raise ValueError("Invalid linear RGBA8 frame")
        target = reference
        if premultiply:
            target = reference.copy()
            target[:, :, :3] *= factor
        codes = np.abs(np.rint(linear * 255) - np.rint(np.clip(target, 0, 1) * 255))
        data["linearControl"] = control_delta(cases, size, 0, codes / 255, "linearMaximum")
        data["linearControl"]["failedPixels"] = int(np.count_nonzero(codes.max(axis=2)))
    if data.get("encoding") == "sRGB":
        if backend != "EEVEE":
            raise ValueError("An sRGB presentation frame needs an EEVEE reference")
        rgb = np.maximum(reference[:, :, :3], 0.0)
        reference[:, :, :3] = np.where(rgb <= 0.0031308, 12.92 * rgb,
                                       1.055 * np.power(rgb, 1 / 2.4) - 0.055)
    if premultiply:
        reference[:, :, :3] *= factor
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
    optical = refraction or glass_mix
    if backend == "CPU" and (is_closure or translucent or metallic or grouped or optical or lit_image):
        # This extra control never replaces the normal MIS render or its failure count.
        world = bpy.context.scene
        meshes = [obj for obj in world.objects if obj.type == "MESH"]
        if (scene["bounces"] or scene["environment"] or len(scene["lights"]) != 1
                or scene["lights"][0]["distance"] >= 0 or scene["lights"][0]["area"]):
            raise ValueError("The direct lighting control requires a sun-only grid")
        if optical:
            data["opticalControl"] = optical_grid(world, scene, cases, size, meshes)
        elif lit_image:
            if len(meshes) != len(cases):
                raise ValueError("Missing inclined texture panels")
        elif any(abs((obj.matrix_world @ vertex.co).z) > 1e-6
                 for obj in meshes for vertex in obj.data.vertices):
            raise ValueError("The direct lighting control requires a coplanar sun-only grid")

        def observe(control):
            """Report a second render without changing the primary error map."""
            worker["capture"](world, scene, root / control)
            image = np.fromfile(root / f"{control}.bin", "<f4").reshape(native.shape).astype(np.float64)
            result = control_delta(cases, size, threshold, np.abs(image - native),
                                   f"{control}Maximum")
            data[f"{control}Control"] = result
            print(f"Cycles {control} control", result, flush=True)
            return image

        if optical:
            optical_controls(world, meshes, cases, size, threshold, reference, observe,
                             data["opticalControl"])
        elif translucent or lit_image:
            # The lit panels use a zero-angle sun parallel to the camera.
            # Only a shared boundary can change visibility in this layout.
            if lit_image and scene["lights"][0]["position"] != [0, 0, 1]:
                raise ValueError("Expected a camera-aligned sun for the image shadow replay")
            if translucent and scene["lights"][0]["position"][2] >= 0:
                raise ValueError("The transmission control requires backlighting")
            visibility = [obj.visible_shadow for obj in meshes]
            try:
                for obj in meshes:
                    obj.visible_shadow = False
                observe("shadowless")
            finally:
                for obj, state in zip(meshes, visibility):
                    obj.visible_shadow = state
        if not translucent:
            lighting = world.world.cycles
            previous = lighting.sampling_method
            materials = [(m.cycles, m.cycles.emission_sampling) for m in bpy.data.materials]
            try:
                lighting.sampling_method = "NONE"
                for material, _ in materials:
                    material.emission_sampling = "NONE"
                observe("direct")
            finally:
                lighting.sampling_method = previous
                for material, method in materials:
                    material.emission_sampling = method
        if lit_image:
            # Isolate normal interpolation from direct-light sampling. Restore
            # each mesh before the coverage check reuses this Blender scene.
            panels = {obj.data for obj in meshes}
            flags = {mesh: np.empty(len(mesh.polygons), dtype=bool) for mesh in panels}
            for mesh in panels:
                mesh.polygons.foreach_get("use_smooth", flags[mesh])
            try:
                for mesh in panels:
                    mesh.polygons.foreach_set("use_smooth", np.zeros_like(flags[mesh]))
                    mesh.update()
                observe("faceNormal")
            finally:
                for mesh in panels:
                    mesh.polygons.foreach_set("use_smooth", flags[mesh])
                    mesh.update()
    if backend == "CPU" and (image_signal or lit_image):
        if lit_image or cases[0]["socket"].startswith("lookup-"):
            data["lookupControl"] = lookup_control(root, scene, cases, size, worker, delta, threshold)
            print("Dependent image lookups", data["lookupControl"], flush=True)
            if lit_image:
                combined = np.fromfile(root / "uvShadowless.bin", "<f4").reshape(native.shape)
                if not np.isfinite(combined).all():
                    raise ValueError("Nonfinite shadowless coordinate replay")
                data["uvShadowlessControl"] = control_delta(
                    cases, size, threshold, np.abs(combined - native), "uvShadowlessMaximum")
                print("Shadowless geometric UV control", data["uvShadowlessControl"], flush=True)
        else:
            data["texelControl"] = texel_control(root, scene, cases, size, worker, delta, threshold)
            print("Texel selection", data["texelControl"], flush=True)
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
    if "isolatedLights" in data:
        summary += (f", sum of isolated lights {data['isolatedLights']['passed']}/{len(cases)}, "
                    f"RGBA max {data['isolatedLights']['maximum']:.7g}")
    linear_passed = data.get("linearControl", {}).get("passed", len(cases))
    if data.get("linearReadback"):
        summary += f", linear {linear_passed}/{len(cases)}"
    data.update(programs=True, highQualityNormals=high_quality, engine=engine, threshold=threshold, version=bpy.app.version_string,
                samples=scene["samples"], bounces=scene["bounces"], summary=summary)
    (root / "results.json").write_text(json.dumps(data, indent=2, allow_nan=False), encoding="utf-8")
    print(summary, flush=True)
    if (passed != len(cases) or linear_passed != len(cases) or
            any(data[k]["passed"] != len(cases) for k in ("photometryControl", "linearPhotometryControl")
                if k in data) or
            ("isolatedLights" in data and data["isolatedLights"]["passed"] != len(cases))):
        raise RuntimeError("Material composition differs from Blender")


if __name__ == "__main__":
    folder, kind, *peers = sys.argv[sys.argv.index("--") + 1:]
    compare(Path(folder), kind)
    for peer in peers:
        compare(Path(peer), kind, paired_reference=Path(folder))
