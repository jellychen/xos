"""Generate a polygonal rotor with known multi-use edges and intersecting fasteners."""

import argparse
import math
from pathlib import Path


def rotor(sectors):
    """Return a vented ring with an indexed hub, stepped teeth and through holes."""
    points, faces = [], []
    vertices = {}

    def vertex(x, y, z):
        """Weld deliberately shared corners by their exact construction coordinates."""
        key = (x, z, -y)
        if key not in vertices:
            points.append(key)
            vertices[key] = len(points)
        return vertices[key]

    def circle(radius, angle, height):
        """Produce one right-handed, Y-up OBJ vertex."""
        return vertex(radius * math.cos(angle), radius * math.sin(angle), height)

    # Radial stations cover the hub, twisted spokes, outer bearing track and teeth.
    profile = [
        (1.25, 1.12), (1.34, 1.21), (1.52, 1.21), (1.65, 1.08), (1.72, .78),
        (1.85, .68), (2.05, .68), (2.35, .68), (2.65, .68), (2.86, .68),
        (3., .48), (3.15, .42), (3.35, .42), (3.65, .42), (4., .42),
        (4.35, .42), (4.7, .42), (5.1, .42), (5.5, .42), (5.9, .42),
        (6.25, .42), (6.55, .42), (6.75, .42), (6.95, .42), (7.1, .63),
        (7.22, .69), (7.45, .69), (7.8, .69), (8.15, .69), (8.35, .69),
        (8.48, .55), (8.68, .55), (8.85, .45), (9., .45), (9.48, .45)
    ]
    step = math.tau / sectors

    def node(row, side, sign):
        """Map a grid corner to a cyclic ring with a swept spoke section."""
        radius, height = profile[row]
        sweep = .23 * min(1., max(0., (radius - 3.35) / (6.55 - 3.35)))
        angle = (side % sectors) * step + sweep
        if row == 34:
            angle += (.26 if side % 6 == 0 else -.26) * step
        return circle(radius, angle, sign * height)

    def filled(row, side):
        """Leave the bore, spoke windows, cooling slots and tooth gaps open."""
        if row < 0 or row + 1 >= len(profile):
            return False
        if row == 33 and side % 6 >= 3:
            return False
        if 12 <= row < 21:
            margin = 3 if row in (12, 20) else 2
            return margin <= side % 16 < 16 - margin
        if row == 30 and side % 12 in (5, 6):
            return False
        return True

    for row in range(len(profile) - 1):
        for side in range(sectors):
            if not filled(row, side):
                continue
            grid = [(row, side), (row + 1, side), (row + 1, side + 1), (row, side + 1)]
            bottom = [node(i, j, -1) for i, j in grid]
            top = [node(i, j, 1) for i, j in grid]
            faces.append(bottom[::-1])
            faces.append(top)
            for i, neighbor in enumerate(((row, side - 1), (row + 1, side),
                                          (row, side + 1), (row - 1, side))):
                if not filled(*neighbor):
                    j = (i + 1) % 4
                    faces.append([bottom[i], bottom[j], top[j], top[i]])

            # Every raised vane deliberately retains both opposing interface faces.
            # Each perimeter side then has four uses in the original OBJ.
            if (row in (13, 15, 17, 19) and side % 16 in (4, 7, 10)) or (
                    row == 32 and side % 6 == 1):
                height = .37 if row < 21 else .29
                cap = []
                for source in top:
                    x, y, z = points[source - 1]
                    cap.append(vertex(x, -z, y + height))
                faces.append(top[::-1])
                for i in range(4):
                    j = (i + 1) % 4
                    faces.append([top[i], top[j], cap[j], cap[i]])
                faces.append(cap)

    # Axially stepped heads cross the face grid without sharing its vertices.
    # Their inset sockets remain visible after removing the buried surfaces.
    for radius, count, base, offset, size in (
            (2.35, 12, .68, .0, .20), (7.8, 24, .69, .23, .31)):
        for bolt in range(count):
            theta = math.tau * bolt / count + offset + .33 * step
            x, y = radius * math.cos(theta), radius * math.sin(theta)
            previous = []
            for scale, height in ((1., -.24), (1., .25), (.84, .32), (.47, .32), (.47, .17)):
                ring = []
                for corner in range(12):
                    angle = theta + math.tau * corner / 12 + .115
                    ring.append(vertex(x + scale * size * math.cos(angle),
                                       y + scale * size * math.sin(angle), base + height))
                if previous:
                    for i in range(12):
                        j = (i + 1) % 12
                        faces.append([previous[i], previous[j], ring[j], ring[i]])
                else:
                    faces.append(ring[::-1])
                previous = ring
            faces.append(previous)

    return points, faces


def main():
    """Write an unmodified diagnostic input without running a mesh repair utility."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    parser.add_argument("--sectors", type=int, default=192)
    args = parser.parse_args()
    if args.sectors < 96 or args.sectors % 48:
        parser.error("sectors must be a multiple of 48 at least 96")
    points, faces = rotor(args.sectors)
    with args.output.open("x", encoding="ascii") as stream:
        stream.write("o VentedRotor\n")
        for x, y, z in points:
            stream.write(f"v {x:.10g} {y:.10g} {z:.10g}\n")
        for face in faces:
            stream.write("f " + " ".join(map(str, face)) + "\n")
    print(f"{len(points)} vertices, {len(faces)} faces")


if __name__ == "__main__":
    main()
