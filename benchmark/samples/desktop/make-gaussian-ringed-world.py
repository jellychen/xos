"""Write an original ringed planet as a binary Gaussian Splatting PLY fixture."""

import argparse
import math
from pathlib import Path
import random
import struct


PLANET_COUNT = 18_000
RING_COUNT = 28_000
MOON_COUNT = 1_800
SH_DC = 0.2820947918


def normal_rotation(x, y, z):
    """Rotate a thin splat's local Z axis onto the supplied unit normal."""
    w = math.sqrt(max(0.0, 0.5 * (1.0 + z)))
    return (w, -y / (2 * w), x / (2 * w), 0.0) if w > 1e-5 else (0, 1, 0, 0)


def spheroid(center, radius, count, moon=False):
    """Lay tangent Gaussians across a sphere with procedural bands and shading."""
    for i in range(count):
        y = 1.0 - 2.0 * (i + 0.5) / count
        latitude_radius = math.sqrt(1.0 - y * y)
        angle = 2.3999632297 * i
        x = latitude_radius * math.cos(angle)
        z = latitude_radius * math.sin(angle)
        light = max(0.0, -0.44 * x + 0.49 * y + 0.75 * z) ** 0.61
        stripes = math.sin(20 * y + 1.6 * math.sin(3 * angle + 6 * y))
        bands = 0.67 + 0.21 * stripes + 0.09 * math.sin(56 * y + 2.8 * x)
        fill = 0.19 + 0.81 * light
        rim = (1.0 - abs(z)) ** 4
        if moon:
            color = (0.33 + 0.27 * light, 0.40 + 0.29 * light, 0.53 + 0.29 * light)
        else:
            color = (
                min(0.99, (1.02 * bands + 0.15) * fill + 0.08 * rim),
                min(0.99, (0.76 * bands + 0.13) * fill + 0.12 * rim),
                min(0.99, (0.49 * bands + 0.18) * fill + 0.25 * rim),
            )
        sigma = radius * (0.069 if moon else 0.021)
        position = tuple(offset + radius * component for offset, component in zip(center, (x, y, z)))
        yield position, color, 0.67, (sigma, sigma, 0.47 * sigma), normal_rotation(x, y, z)


def rings():
    """Sample a tilted ring plane with two gaps and a radial color gradient."""
    rng = random.Random(7291)
    c, s = math.cos(0.25), math.sin(0.25)
    ct, st = math.cos(0.42), math.sin(0.42)
    rotation = normal_rotation(-s * ct, c * ct, st)
    for _ in range(RING_COUNT):
        radius = rng.uniform(1.23, 2.23)
        while 1.66 < radius < 1.75 or 2.065 < radius < 2.11:
            radius = rng.uniform(1.23, 2.23)
        angle = rng.uniform(0.0, math.tau)
        u = radius * math.cos(angle)
        v = radius * math.sin(angle)
        position = (u * c - v * s * st, u * s + v * c * st, -v * ct)
        warm = 2.23 - radius
        brightness = 0.71 + 0.29 * math.cos(angle + 0.65)
        color = ((0.58 + 0.40 * warm) * brightness, (0.69 + 0.14 * warm) * brightness,
                 (0.99 - 0.36 * warm) * brightness)
        strand = 0.70 + 0.23 * math.sin(radius * 166) * math.sin(radius * 23)
        yield position, color, 0.57 * strand, (0.017, 0.017, 0.005), rotation


def write_scene(path):
    """Encode each record using the Graphdeco log scale, opacity and SH conventions."""
    fields = ("x", "y", "z", "f_dc_0", "f_dc_1", "f_dc_2", "opacity",
              "scale_0", "scale_1", "scale_2", "rot_0", "rot_1", "rot_2", "rot_3")
    header = "ply\nformat binary_little_endian 1.0\n"
    header += f"element vertex {PLANET_COUNT + RING_COUNT + MOON_COUNT}\n"
    header += "".join(f"property float {field}\n" for field in fields) + "end_header\n"
    streams = (spheroid((0.0, 0.0, 0.0), 1.0, PLANET_COUNT), rings(),
               spheroid((1.63, 0.77, 0.29), 0.18, MOON_COUNT, moon=True))
    row = struct.Struct("<14f")
    path.parent.mkdir(parents=True, exist_ok=True)
    with path.open("wb") as output:
        output.write(header.encode("ascii"))
        for stream in streams:
            for position, color, opacity, scale, rotation in stream:
                dc = ((channel - 0.5) / SH_DC for channel in color)
                logit = math.log(opacity / (1.0 - opacity))
                output.write(row.pack(*position, *dc, logit, *map(math.log, scale), *rotation))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path, help="Output path ending in .ply")
    write_scene(parser.parse_args().output)
