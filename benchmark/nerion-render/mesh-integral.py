"""Closed-form pixel averages for the four split-panel mesh attribute probes."""

import math
import struct


def corner_weights(x, y, width, height):
    """Integrate all six basis functions over the part of each face inside the pixel."""
    # In panel coordinates the diagonal is x + y = 1. Clip the positive
    # quadrant at that line, then subtract translated triangles to restrict
    # the result to the pixel. Integrate area and the two first moments.
    area = first_x = first_y = 0.0
    for dx, dy, sign in ((0, 0, 1), (width, 0, -1), (0, height, -1), (width, height, 1)):
        size = max(1 - x - dx - y - dy, 0)
        mass = sign * size**2 / (2 * width * height)
        area += mass
        first_x += mass * (x + dx + size / 3)
        first_y += mass * (y + dy + size / 3)
    second_x = x + width / 2 - first_x
    second_y = y + height / 2 - first_y
    rest = 1 - area
    return (area - first_x - first_y, first_y, first_x,
            rest - second_y, rest - second_x, second_x + second_y - rest)


def radial_primitive(t, offset):
    """Integrate hypot(t, offset), including the limit along a coordinate axis."""
    term = offset**2 * math.asinh(t / abs(offset)) if offset else 0
    return (t * math.hypot(t, offset) + term) / 2


def tangent(x, y, step, slope):
    """Integrate the unit tangent projected onto a face of slope dz/dx."""
    # Projecting the axis (y, x, 0) onto a face gives (a²y, x, slope*a²y)
    # with length hypot(x, a*y). The first two normalized coordinates
    # are the Y and X derivatives of that length.
    a = 1 / math.hypot(1, slope)
    tx = ty = 0.0
    for i, j, sign in ((0, 0, 1), (1, 0, -1), (0, 1, -1), (1, 1, 1)):
        u, v = x + i * step, (y + j * step) * a
        tx += sign * radial_primitive(u, v)
        ty += sign * radial_primitive(v, u) / a
    return tuple(0.5 + 0.375 * t / step**2 for t in (tx, ty, slope * tx))


def panel_pixel(i, j, size, ridge):
    """Return the sixteen independent linear RGB integrals for one pixel of a panel pair."""
    step = 1 / size
    right = i >= size // 2
    weights = corner_weights((i % (size // 2)) * 2 * step, j * step, 2 * step, step)
    a, b, c = (weights[k] + weights[k + 3] for k in range(3))
    tx, ty, tz = tangent(i * step - 0.5, j * step - 0.5, step, (-2 if right else 2) * ridge)

    # Only the two welded ridge vertices have nonzero curvature relative
    # to a plane. Each has two lateral edges, one diagonal and one vertical
    # edge. Average with the immediate neighbors before interpolation.
    cosine = -ridge * (2 / math.hypot(0.5, ridge) + 1 / math.sqrt(1.25 + ridge**2)) / 4
    excess = math.acos(cosine) / math.pi - 0.5
    influence = (1/3, 1/2, 2/5, 2/5, 1/2, 2/5)
    if right:
        influence = (2/5, 2/5, 1/2, 1/2, 2/5, 1/3)
    pointiness = 0.5 + excess * sum(x * y for x, y in zip(weights, influence))
    # The original edge sets have representatives 0 and 4. These are
    # the unsigned lookup3 outputs for those two one-word inputs.
    island = (1493221090 if right else 2501500005) / 4294967295
    colors = [(a, b, 0), (a,)*3, (b,)*3, (c,)*3, (tx, ty, tz),
              (tx,)*3, (ty,)*3, (tz,)*3, (pointiness,)*3, (island,)*3,
              (pointiness, island, a), (b, ty, pointiness)]
    colors.extend(tuple(w * k for k in (0.83, 0.61, 0.22)) for w in (pointiness, island, b, tx))
    return colors


def mesh_integral(directory, audit):
    """Measure the full buffers against the pixel integral without changing the strict verdict."""
    size = audit["tileSize"]
    if size < 2 or size % 2 or len(audit["tiles"]) != 64 or audit["engine"] != "Cycles":
        raise ValueError("Expected four rows of even-sized linear split-panel cells")
    frames = {}
    sources = [("native", "native.bin"), ("cycles", "frame.bin")]
    if audit.get("proceduralControl"):
        sources.append(("procedural", "procedural.bin"))
    for label, name in sources:
        data = (directory / name).read_bytes()
        frames[label] = struct.unpack(f"<{size**2 * 64 * 4}f", data)
        if not all(map(math.isfinite, frames[label])):
            raise ValueError(f"Invalid mesh integral frame {name}")
    errors = {label: [[] for _ in range(64)] for label in frames}
    for row, ridge in enumerate((0, 0.125, 0.375, -0.375)):
        for j in range(size):
            for i in range(size):
                for col, rgb in enumerate(panel_pixel(i, j, size, ridge)):
                    start = 4 * ((row * size + j) * size * 16 + col * size + i)
                    for label, data in frames.items():
                        errors[label][16 * row + col].extend(
                            abs(data[start + k] - v) for k, v in enumerate((*rgb, 1)))
    result = {}
    for label, cells in errors.items():
        maxima = [max(cell) for cell in cells]
        for tile, maximum in zip(audit["tiles"], maxima):
            tile[label + "IntegralMaximum"] = maximum
        result[label + "Integral"] = dict(
            passed=sum(x <= audit["threshold"] for x in maxima),
            maximum=max(maxima), mae=sum(map(sum, cells)) / (size**2 * 64 * 4))
    return result
