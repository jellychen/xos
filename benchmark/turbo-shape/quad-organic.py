"""Build seeded, closed organic test surfaces for the file-based quadrangulation gate."""

import argparse
import math
from pathlib import Path
import random

FAMILIES = ("spindle", "waist", "lobes", "bent", "ripple", "coil", "trefoil", "linked")
TAU = math.tau


def unit(v):
    """Normalize one nonzero tangent or frame vector."""
    length = math.hypot(*v)
    return tuple(x / length for x in v)


def cross(a, b):
    """Construct a perpendicular frame axis."""
    x, y, z = a
    u, v, w = b
    return y * w - z * v, z * u - x * w, x * v - y * u


def surface(kind, rng, uneven=False):
    """Create a perturbed spherical chart or one or two periodic tubular charts."""
    phase = rng.random() * TAU
    frequency = rng.randrange(3, 8)
    amplitude = rng.uniform(.08, .19)
    elongation = rng.uniform(1.25, 2.15)
    vertices, triangles = [], []

    def add(point):
        vertices.append(point)
        return len(vertices)

    def connect(first, second, reverse):
        if len(first) != len(second):
            # Zip the two polylines by advancing the nearer angular midpoint.
            # Both circumferences close exactly once, including the final triangle.
            i = j = 0
            m, n = len(first), len(second)
            while i < m or j < n:
                a, b = first[i % m], second[j % n]
                if (2 * i + 1) * n <= (2 * j + 1) * m:
                    i += 1
                    tri = (a, first[i % m], b)
                else:
                    j += 1
                    tri = (a, second[j % n], b)
                triangles.append(tri[::-1] if reverse else tri)
            return
        for j, a in enumerate(first):
            k = (j + 1) % len(first)
            b, c, d = first[k], second[k], second[j]
            if reverse:
                b, d = d, b
            if rng.randrange(2):
                triangles.extend(((a, b, c), (a, c, d)))
            else:
                triangles.extend(((a, b, d), (b, c, d)))

    if kind in FAMILIES[:4]:
        rows, columns = rng.randrange(23, 35), rng.randrange(38, 58)

        def point(u, v):
            t, s = math.sin(u), math.cos(u)
            r, x, z = s, 0., t * elongation
            if kind == "spindle":
                r *= 1. + amplitude * math.cos(frequency * u + phase)
            elif kind == "waist":
                r *= .68 - .32 * math.cos(4 * u) + .09 * t
            elif kind == "lobes":
                r *= 1. + amplitude * s * math.sin(frequency * v + 3 * t + phase)
            else:
                x = .72 * math.sin(2.85 * t + phase)
                r *= .65 + .17 * math.sin(5 * t + phase)
            return x + r * math.cos(v), r * math.sin(v), z

        bottom = add(point(-math.pi / 2, 0))
        rings = []
        for i in range(1, rows):
            u = math.pi * (i / rows - .5)
            width = columns + rng.randint(-4, 4) if uneven and 1 < i < rows - 1 else columns
            rings.append([add(point(u, TAU * j / width)) for j in range(width)])
        top = add(point(math.pi / 2, 0))
        for j in range(columns):
            k = (j + 1) % columns
            triangles.extend(((bottom, rings[0][k], rings[0][j]),
                              (top, rings[-1][j], rings[-1][k])))
        for a, b in zip(rings, rings[1:]):
            connect(a, b, False)
    else:
        rows, columns = rng.randrange(56, 83), rng.randrange(16, 26)
        if kind == "trefoil":
            rows *= 2

        def center(u):
            if kind == "trefoil":
                r = 2 + .64 * math.cos(3 * u + phase)
                return r * math.cos(2 * u), r * math.sin(2 * u), .64 * math.sin(3 * u + phase)
            z = .4 * math.cos(3 * u + phase) if kind == "coil" else 0.
            return 2 * math.cos(u), 2 * math.sin(u), z

        for component in range(2 if kind == "linked" else 1):
            rings = []
            for i in range(rows):
                u = TAU * i / rows
                p = center(u)
                tangent = unit(tuple(b - a for a, b in zip(center(u - 1.e-5), center(u + 1.e-5))))
                normal = unit(cross(tangent, (0., 0., 1.)))
                binormal = cross(normal, tangent)
                ring = []
                width = columns + rng.randint(-3, 3) if uneven else columns
                for j in range(width):
                    v = TAU * j / width
                    radius = .26 if kind in ("linked", "trefoil") else .48
                    radius *= 1 + amplitude * math.sin(frequency * u + 2 * v + phase)
                    a, b = radius * math.cos(v), radius * math.sin(v)
                    x, y, z = (c + a * e + b * f for c, e, f in zip(p, normal, binormal))
                    ring.append(add((x + 2, -z, y) if component else (x, y, z)))
                rings.append(ring)
            for i in range(rows):
                connect(rings[i], rings[(i + 1) % rows], True)
    return vertices, triangles


def main():
    """Write one OBJ per case without overwriting earlier test inputs."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path)
    parser.add_argument("--count", type=int, default=120)
    parser.add_argument("--first", type=int, default=0)
    parser.add_argument("--seed", type=int, default=20261218)
    parser.add_argument("--uneven", action="store_true", help="Vary the vertex count across rings")
    args = parser.parse_args()
    if args.first < 0 or args.count < 1:
        parser.error("Expected a nonnegative first index and a positive count")
    args.folder.mkdir(parents=True, exist_ok=True)
    for index in range(args.first, args.first + args.count):
        kind = FAMILIES[index % len(FAMILIES)]
        vertices, triangles = surface(kind, random.Random(args.seed + 104729 * index), args.uneven)
        with (args.folder / f"{index:06}-{kind}.obj").open("x") as stream:
            stream.writelines("v %.9g %.9g %.9g\n" % p for p in vertices)
            stream.writelines("f %d %d %d\n" % t for t in triangles)


if __name__ == "__main__":
    main()
