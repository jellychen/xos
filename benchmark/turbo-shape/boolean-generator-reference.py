"""Compare oriented cap contours and solid integrals against independent Blender Exact cuts."""

from collections import Counter
import csv
import gzip
import hashlib
import io
import json
import math
from pathlib import Path
import subprocess
import sys

REFERENCE = Path(__file__).with_name("boolean-generator-reference.json")
SEEDS = [i * 7919 % 100000 for i in range(127)] + [90478]


def sub(a, b):
    """Subtract coordinates without narrowing the accumulator."""
    return tuple(x - y for x, y in zip(a, b))


def cross(a, b):
    """Return an oriented double-area vector."""
    return (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2],
            a[0] * b[1] - a[1] * b[0])


def outline(edges):
    """Remove internal cap chords and redundant collinear subdivisions, preserving winding."""
    following = {}
    for (a, b), count in edges.items():
        if count != 1:
            raise ValueError("Repeated cap side")
        if (b, a) in edges:
            continue
        if a in following:
            raise ValueError("Branched cap")
        following[a] = b

    rings = []
    while following:
        start = next(iter(following))
        point, ring = start, []
        while not ring or point != start:
            ring.append(point)
            point = following.pop(point)
        simple = []
        for i, p in enumerate(ring):
            a, b = ring[i-1], ring[(i+1) % len(ring)]
            u, v = sub(p, a), sub(b, a)
            if math.hypot(*cross(u, v)) <= 1e-6 * math.hypot(*v):
                continue
            grid = tuple(round(x * 65536) for x in p)
            if max(abs(x - q / 65536) for x, q in zip(p, grid)) > 1e-6:
                raise ValueError(f"Cap corner left the control grid at {p}")
            simple.append(grid)
        if len(simple) < 3:
            raise ValueError("Collapsed rim")
        rings.append(min(simple[i:] + simple[:i] for i in range(len(simple))))
    return sorted(rings)


def measures(polygons):
    """Integrate planar oriented polygons without requiring matching internal diagonals."""
    volume, area = 0., 0.
    caps = Counter()
    for polygon in polygons:
        if len(polygon) < 3 or not all(math.isfinite(v) for p in polygon for v in p):
            raise ValueError("Invalid face")
        first = polygon[0]
        if all(p[2] == first[2] for p in polygon):
            caps.update(zip(polygon, polygon[1:] + polygon[:1]))
        normal = [0., 0., 0.]
        for b, c in zip(polygon[1:], polygon[2:]):
            vector = cross(sub(b, first), sub(c, first))
            for k in range(3):
                normal[k] += vector[k]
        area += math.hypot(*normal) / 2
        volume += sum(x * y for x, y in zip(first, normal)) / 6
    rings = outline(caps)
    payload = json.dumps(rings, separators=(",", ":")).encode()
    return [hashlib.sha256(payload).hexdigest(), volume, area, sum(map(len, rings))]


def capture(path):
    """Build each solid in a disposable factory scene and evaluate the Exact modifier stack."""
    import bpy

    def prism(ring, low, high, shift=0):
        points = [(x, y, low) for x, y in ring] + [(x + shift, y, high) for x, y in ring]
        n = len(ring)
        faces = [tuple(reversed(range(n))), tuple(range(n, 2*n))]
        for i in range(n):
            j = (i + 1) % n
            faces.append((i, j, n+j, n+i))
        data = bpy.data.meshes.new("Solid")
        data.from_pydata(points, [], faces)
        obj = bpy.data.objects.new("Control", data)
        bpy.context.collection.objects.link(obj)
        return obj

    cases = {}
    for seed in SEEDS:
        n = 3 + seed % 30
        height = 1 + (seed // 30 % 31) / 32
        tilt = (seed // 930 % 17 - 8) / 32
        radius = .625 + (seed // 15810 % 17) / 32
        ring = []
        for i in range(n):
            angle = seed * .721402975 + 2 * math.pi * i / n
            scale = .625 if seed % 4 == 0 and i % 2 == 0 else 1
            x = 2 + round(65536 * radius * scale * math.cos(angle)) / 65536
            y = round(65536 * scale * math.sin(angle)) / 65536
            ring.append((x, y))
        plate = prism([(-5, -3), (5, -3), (5, 3), (-5, 3)], 0, height)
        tools = []
        if seed % 3 == 1:
            tools.append(prism([(-3, -1), (-1, -1), (-1, 1), (-3, 1)], -1, 3))
        tools.append(prism(ring, -1, 3, tilt))
        for tool in tools:
            cut = plate.modifiers.new("Hole", "BOOLEAN")
            cut.operation, cut.solver, cut.object = "DIFFERENCE", "EXACT", tool
        evaluated = plate.evaluated_get(bpy.context.evaluated_depsgraph_get())
        result = evaluated.to_mesh()
        faces = [[tuple(result.vertices[i].co) for i in f.vertices] for f in result.polygons]
        cases[str(seed)] = measures(faces)
        evaluated.to_mesh_clear()
        for obj in [plate, *tools]:
            mesh = obj.data
            bpy.data.objects.remove(obj, do_unlink=True)
            bpy.data.meshes.remove(mesh)
    path.write_text(json.dumps({"blender": bpy.app.version_string, "cases": cases}, indent=2) + "\n")


def verify(program):
    """Check every control and disallow missing, extra or reordered cases."""
    fixture = json.loads(REFERENCE.read_text())
    result = subprocess.run([program, "--reference"], check=True, text=True, stdout=subprocess.PIPE)
    lines = iter(result.stdout.splitlines())
    peak_volume, peak_area, corners = 0., 0., 0
    for seed in SEEDS:
        index, n = map(int, next(lines).split())
        if index != seed:
            raise ValueError(f"Unexpected case {index}, expected {seed}")
        faces = []
        for _ in range(n):
            values = list(map(float, next(lines).split()))
            faces.append([tuple(values[i:i+3]) for i in range(0, len(values), 3)])
        digest, volume, area, count = measures(faces)
        expected, v, a, k = fixture["cases"][str(seed)]
        if digest != expected or k != count:
            raise ValueError(f"Oriented boundary mismatch at seed {seed}, {count} vs {k} corners")
        if not math.isclose(volume, v, rel_tol=2e-7) or not math.isclose(area, a, rel_tol=2e-7):
            raise ValueError(f"Solid integral mismatch at {seed}, {volume, area} vs {v, a}")
        peak_volume = max(peak_volume, abs(volume - v))
        peak_area = max(peak_area, abs(area - a))
        corners += count
    if next(lines, None) is not None or len(fixture["cases"]) != len(SEEDS):
        raise ValueError("Incorrect corpus length")
    print(f"Blender {fixture['blender']} Exact, {len(SEEDS)} solids, {corners} oriented corners, "
          f"peak volume error {peak_volume:.9g}, peak area error {peak_area:.9g}")


def verify_stress(program):
    """Compare all published volumes and count only witnessed contact rejections."""
    result = subprocess.run([program, "--full"], check=True, text=True, stdout=subprocess.PIPE)
    rows = csv.reader(io.StringIO(result.stdout))
    operations = ("union", "intersection", "minus", "reverse", "xor")
    contacts = Counter()
    peak = dict.fromkeys(operations, 0.)
    empty, accepted = 0, 0
    with gzip.open(REFERENCE.with_name("boolean-volumes.csv.gz"), "rt") as reference:
        for row, old in zip(rows, csv.DictReader(reference), strict=True):
            if row[0] != old["id"]:
                raise ValueError(f"Wrong pair {row[0]} vs {old['id']}")
            for name, value in zip(operations, row[1:], strict=True):
                if value == "contact":
                    contacts[name] += 1
                    continue
                expected, actual = float(old[name]), float(value)
                delta = abs(expected - actual)
                if delta > 1e-6 or not math.isfinite(delta) or (expected == 0) != (actual == 0):
                    raise ValueError(f"Pair {row[0]} {name} volume {actual} vs {expected}")
                accepted += 1
                empty += actual == 0
                peak[name] = max(peak[name], delta)
    if contacts != {"union": 5000, "xor": 41754} or accepted != 203246:
        raise ValueError(f"Unexpected contact counts {contacts}, {accepted} accepted")
    print(f"Checked {accepted} editable results, {empty} empty, contacts {dict(contacts)}")
    print(f"Maximum absolute volume errors {peak}")


if __name__ == "__main__":
    if "--" in sys.argv:
        capture(Path(sys.argv[sys.argv.index("--") + 1]))
    elif sys.argv[1] == "--stress":
        verify_stress(sys.argv[2])
    else:
        verify(sys.argv[1])
