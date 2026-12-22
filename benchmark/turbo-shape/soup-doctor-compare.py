"""Compare MeshFix and SoupDoctor on the same polygon OFF inputs, without linking either program."""

import argparse
import csv
import subprocess
import sys
import tempfile
from pathlib import Path


def prism(origin=(0, 0, 0), concave=False):
    """Return a square or L-shaped prism, keeping both caps as single polygons."""
    x, y, z = origin
    shape = [(0, 0), (1, 0), (1, 1), (0, 1)]
    if concave:
        shape = [(0, 0), (2, 0), (2, 1), (1, 1), (1, 2), (0, 2)]
    count = len(shape)
    points = [(x + a, y + b, z + h) for h in (0, 1) for a, b in shape]
    faces = [list(reversed(range(count)))]
    for i in range(count):
        j = (i + 1) % count
        faces.append([i, j, j + count, i + count])
    faces.append(list(range(count, 2 * count)))
    return points, faces


def combined(offset, weld=False):
    """Keep coincident vertices separate unless the test specifically needs a shared fan."""
    points, faces = prism()
    more, sides = prism(offset)
    ids = []
    for point in more:
        if weld and point in points:
            ids.append(points.index(point))
        else:
            ids.append(len(points))
            points.append(point)
    return points, faces + [[ids[i] for i in face] for face in sides]


def examples():
    """Small analytic cases with a known union volume or a known missing lid."""
    yield "box", prism(), 1
    yield "concave", prism(concave=True), 3
    points, faces = prism()
    yield "open", (points, faces[:-1]), 1
    yield "duplicate", (points, faces + [faces[0]]), 1
    yield "winding", (points, [faces[0][::-1], *faces[1:]]), 1
    yield "disjoint", combined((3, 0, 0)), 2
    yield "shared-point", combined((1, 1, 1), True), 2
    yield "shared-edge", combined((1, 1, 0), True), 2
    yield "overlap", combined((.5, .5, .5)), 1.875
    yield "coplanar", combined((.5, 0, 0)), 1.5
    yield "shared-side", combined((1, 0, 0)), 2
    yield "welded-side", combined((1, 0, 0), True), 2


def measure(program, path, repair):
    """Use a common signed volume and final diagnostic for either mesh."""
    command = [program, "--repair" if repair else "--inspect", path]
    output = subprocess.check_output(command, text=True, timeout=30)
    status, faces, polygons, volume, retained = output.strip().split(",")
    return status, int(faces), int(polygons), float(volume), int(retained)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("program", type=Path)
    parser.add_argument("meshfix", type=Path)
    args = parser.parse_args()
    reference = args.meshfix.resolve()
    writer = csv.writer(sys.stdout, lineterminator="\n")
    writer.writerow(["case", "input_faces", "volume", "status", "faces", "polygons",
                     "measured", "retained", "ref_status", "ref_faces", "ref_polygons", "ref_volume"])
    failed = []
    with tempfile.TemporaryDirectory() as tmp:
        for name, (points, faces), expected in examples():
            source = Path(tmp) / (name + ".off")
            output = Path(tmp) / (name + "-fixed.off")
            with source.open("w", encoding="ascii") as stream:
                print("OFF", file=stream)
                print(len(points), len(faces), 0, file=stream)
                for point in points:
                    print(*point, file=stream)
                for face in faces:
                    print(len(face), *face, file=stream)
            result = measure(args.program, source, True)
            if result[0] != "clean" or abs(result[3] - expected) > 1e-5:
                failed.append(name)
            try:
                subprocess.run([reference, source, output], cwd=tmp, capture_output=True,
                               timeout=30, check=True)
                baseline = measure(args.program, output, False)[:4]
            except (subprocess.SubprocessError, ValueError):
                baseline = ("failed", "", "", "")
            writer.writerow([name, len(faces), expected, *result, *baseline])
    if failed:
        raise SystemExit(f"Unresolved analytic cases: {failed}")


if __name__ == "__main__":
    main()
