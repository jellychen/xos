"""Capture Blender BMesh face regions and compare coordinates and directed face loops."""

from collections import Counter
import gzip
import json
import math
from pathlib import Path
import subprocess
import sys


def cases():
    """Include skewed internal rails meeting straight, concave and hole boundaries."""
    patterns = {
        "single": [12],
        "pair": [11, 12],
        "strip": [11, 12, 13],
        "rectangle": [6, 7, 11, 12],
        "elbow": [6, 7, 11],
        "tee": [6, 7, 8, 12, 17],
        "cross": [7, 11, 12, 13, 17],
        "u": [6, 8, 11, 13, 16, 17, 18],
        "hole": [6, 7, 8, 11, 13, 16, 17, 18],
        "islands": [6, 7, 17, 18],
        "block": [6, 7, 8, 11, 12, 13, 16, 17, 18],
    }
    for shear in (0.0, .375, -.75):
        for skew in (0.0, .125):
            points = [(x + shear * y + skew * (x % 2) * (y % 2), y, 0.)
                      for y in range(6) for x in range(6)]
            faces = [(i, i + 1, i + 7, i + 6) for i in range(30) if i % 6 < 5]
            for name, selection in patterns.items():
                yield f"{name}-{shear}-{skew}", points, faces, selection
    points = [(x, y, 0.) for y in range(4) for x in range(4)]
    faces = [(i, i+1, i+5, i+4) for i in range(12) if i % 4 < 3]
    for bits in range(1, 512):
        yield f"grid-{bits}", points, faces, [f for f in range(9) if bits & (1 << f)]
    yield "full-sheet", points, faces, list(range(9))
    yield "sheet-with-hole", points, faces[:4] + faces[5:], list(range(8))
    yield "touch-boundary", points, faces, [0, 1, 3]
    for z in (0., .125, -.375):
        # One long perimeter includes unequal collinear subsegments, with no internal rail.
        points = [(0, 0, 0), (.25, 0, 0), (1, 0, 0), (2, 0, 0), (2, 1, z),
                  (1.5, 1, .75*z), (.5, 1, .25*z), (0, 1, 0)]
        yield f"ngon-{z}", points, [tuple(range(8))], [0]
    # Test a closed mesh with folds and two unrelated normal directions.
    points = [(x, y, z) for z in (0, 1) for x, y in ((0, 0), (1, 0), (1, 1), (0, 1))]
    faces = [(0, 3, 2, 1), (0, 1, 5, 4), (1, 2, 6, 5), (2, 3, 7, 6),
             (3, 0, 4, 7), (4, 5, 6, 7)]
    for name, ids in (("fold", [0, 1]), ("corner", [0, 1, 2]), ("opposite", [0, 5])):
        yield name, points, faces, ids


def capture(path):
    """Run only inside an isolated Blender with a new BMesh for each test."""
    import bmesh
    import bpy
    from mathutils import Vector

    if not bpy.app.background:
        raise RuntimeError("Capture requires background mode")
    data = {"blender": bpy.app.version_string, "results": {}}
    for name, points, faces, ids in cases():
        for tool in ("inset", "extrude"):
            mesh = bmesh.new()
            verts = [mesh.verts.new(p) for p in points]
            polygons = [mesh.faces.new([verts[i] for i in f]) for f in faces]
            mesh.normal_update()
            chosen = [polygons[i] for i in ids]
            if tool == "inset":
                bmesh.ops.inset_region(mesh, faces=chosen, use_even_offset=True,
                                       use_boundary=True, use_edge_rail=False,
                                       use_interpolate=True, thickness=.0625, depth=0.)
            else:
                # Match the operator's independent displacement along each region normal.
                remaining = set(chosen)
                groups = []
                while remaining:
                    group = [remaining.pop()]
                    for face in group:
                        for edge in face.edges:
                            for other in edge.link_faces:
                                if other in remaining:
                                    group.append(other)
                                    remaining.remove(other)
                    groups.append(group)
                for group in groups:
                    normal = sum((f.normal for f in group), Vector()).normalized()
                    geom = list({v for f in group for v in f.verts})
                    geom.extend({e for f in group for e in f.edges})
                    result = bmesh.ops.extrude_face_region(mesh, geom=geom + group)
                    cap = [v for v in result["geom"] if isinstance(v, bmesh.types.BMVert)]
                    bmesh.ops.translate(mesh, verts=cap, vec=normal * .0625)
            mesh.verts.index_update()
            data["results"][name + "/" + tool] = (
                [tuple(v.co) for v in mesh.verts],
                [[v.index for v in f.verts] for f in mesh.faces])
            mesh.free()
    path.write_bytes(gzip.compress(json.dumps(data, separators=(",", ":")).encode(), mtime=0))


def loops(faces):
    """Keep winding while allowing a different starting halfedge."""
    return Counter(min(tuple(face[i:] + face[:i]) for i in range(len(face))) for face in faces)


def match(points, faces, coords, polygons):
    """Match coincident but distinct vertex fans bijectively, without welding them."""
    candidates = []
    for p in points:
        choices = [(math.dist(p, q), j) for j, q in enumerate(coords)]
        nearby = sorted((d, j) for d, j in choices if d <= 2.e-5)
        if not nearby:
            return False, min(choices)[0]
        candidates.append(nearby)

    # In a diagonal selection, two separate caps can have exactly the same
    # corner position. Only a permutation preserving every oriented face is valid.
    order = sorted(range(len(points)), key=lambda i: len(candidates[i]))
    mapped = [-1] * len(points)
    occupied = set()
    expected = loops(polygons)

    def visit(depth, peak):
        if depth == len(points):
            actual = [[mapped[v] for v in f] for f in faces]
            if loops(actual) == expected:
                return peak
            return None
        i = order[depth]
        for d, j in candidates[i]:
            if j not in occupied:
                mapped[i] = j
                occupied.add(j)
                result = visit(depth + 1, max(peak, d))
                if result is not None:
                    return result
                occupied.remove(j)
        return None

    result = visit(0, 0.)
    return result is not None, result


def split_spoke(vertices, faces, coords, polygons):
    """Allow exactly one extra cap point when Blender has four incident side walls."""
    def edges(loops):
        return Counter(tuple(sorted((a, b))) for face in loops
                       for a, b in zip(face, face[1:] + face[:1]))

    source = edges(polygons)
    crowded = [edge for edge, n in source.items() if n > 2]
    if len(crowded) != 1 or source[crowded[0]] != 4:
        return False
    start, end = sorted(crowded[0], key=lambda i: coords[i][2])
    lower, upper = tuple(coords[start]), tuple(coords[end])
    if lower[:2] != upper[:2] or lower[2] != 0 or upper[2] != .0625:
        return False
    if Counter(vertices) != Counter(map(tuple, coords)) + Counter([upper]):
        return False
    actual = edges(faces)
    if max(actual.values()) > 2:
        return False
    spokes = [n for (i, j), n in actual.items() if {vertices[i], vertices[j]} == {lower, upper}]
    if spokes != [2, 2]:
        return False
    # Compare all corners in physical space. Virtual merging never touches the test mesh.
    return loops([[vertices[v] for v in f] for f in faces]) == loops(
        [[tuple(coords[v]) for v in f] for f in polygons])


def diagram(path, panels, version):
    """Project selected polygons and walls directly from three independent vertex lists."""
    svg = ['<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 1220 1010" width="1220" height="1010">',
           '<rect width="1220" height="1010" fill="#f8fafc"/>',
           '<g font-family="PingFang SC, Microsoft YaHei, sans-serif" fill="#15334a">']
    rows = [
        ("pair-0.375-0.125/inset", "共线边内插", "中间点沿轮廓法向移动", "保留倾斜的内部边"),
        ("elbow-0.0-0.0/inset", "凹角内插", "连通的三面整体收缩", "凹角没有多余三角面"),
        ("hole-0.0-0.0/extrude", "环形挤出", "外圈和孔口都有侧壁", "内部共享边保持相连"),
        ("grid-239/extrude", "孔与外圈接触", "红线处的几何位置相同", "两侧的拓扑不同"),
    ]
    columns = (392, 718, 1044)

    def text(x, y, label, size=17, weight=400, center=False):
        anchor = "middle" if center else "start"
        svg.append(f'<text x="{x}" y="{y}" font-size="{size}" font-weight="{weight}" '
                   f'text-anchor="{anchor}">{label}</text>')

    text(28, 44, "区域内插与挤出", 28, 650)
    text(28, 76, "仅显示选区和新增侧壁。厚度与高度均为 0.0625，挤出图的高度方向放大 4 倍。", 16)
    for x, title in zip(columns, ("选中的面", "Blender " + version, "Turbo Shape")):
        text(x, 119, title, 20, 600, True)
    for row, (key, title, line1, line2) in enumerate(rows):
        base = 138 + row * 210
        mid = base + (86 if row == 3 else 105)
        svg.append(f'<path d="M28 {base}H1192" stroke="#c8d6e1"/>')
        text(28, mid - 24, title, 21, 600)
        text(28, mid + 10, line1)
        text(28, mid + 38, line2)
        original, reference, actual = panels[key]
        boundary = set(original[0][i] for face in original[1] for i in face)

        def project(p):
            x, y, z = p
            if row < 2:
                return x, -y
            return x + .55*y, .30*x - .55*y - 4*z

        xy = [project(p) for p in boundary]
        if row >= 2:
            xy += [project((x, y, .0625)) for x, y, _ in boundary]
        xs, ys = zip(*xy)
        scale = min(272 / (max(xs)-min(xs)), 158 / (max(ys)-min(ys)))
        for col, (cx, (verts, faces)) in enumerate(zip(columns, (original, reference, actual))):
            def screen(p):
                a, b = project(p)
                return (cx + scale * (a - (min(xs)+max(xs))/2),
                        mid + scale * (b - (min(ys)+max(ys))/2))

            paint = []
            for face in faces:
                points = [tuple(verts[i]) for i in face]
                if col and all(p in original[0] for p in points):
                    continue
                wall = col and any(p in boundary for p in points)
                fill = "#ffe3a5" if not col else ("#6bb6b9" if wall else "#d3f1ec")
                path_xy = [screen(p) for p in points]
                area = sum(a*d - b*c for (a,b),(c,d) in zip(path_xy, path_xy[1:]+path_xy[:1]))
                if area > 0:
                    continue
                depth = sum(.55*x-y for x,y,z in points) / len(points)
                paint.append((depth, path_xy, fill))
            for depth, polygon, fill in sorted(paint):
                points = " ".join(f"{a:.2f},{b:.2f}" for a,b in polygon)
                svg.append(f'<polygon fill="{fill}" stroke="#18425a" stroke-width="1.6" '
                           f'stroke-linejoin="round" points="{points}"/>')
                for u,v in polygon:
                    svg.append(f'<circle cx="{u:.2f}" cy="{v:.2f}" r="2.8" fill="#163b54"/>')
            if row == 3 and col:
                x, y = screen((2, 2, 0))
                _, top = screen((2, 2, .0625))
                svg.append(f'<path d="M{x:.2f} {y:.2f}V{top:.2f}" fill="none" '
                           'stroke="#db3434" stroke-width="5" stroke-linecap="round"/>')
                text(cx, base + 192, ("一条边连接四个面" if col == 1 else "两条边各连接两个面"),
                     16, 600, True)
    svg.append("</g></svg>")
    path.write_text("\n".join(svg) + "\n")


def run(program, fixture, plot=None):
    """Pair vertices by distance before comparing every directed polygon and its multiplicity."""
    data = json.loads(gzip.decompress(fixture.read_bytes()))
    panels = {}
    errors = []
    complete = Counter()
    separated = []
    peak = 0.
    for name, points, faces, ids in cases():
        for tool in ("inset", "extrude"):
            label = name + "/" + tool
            coords, polygons = data["results"][label]
            request = [f"{len(points)} {len(faces)} {len(ids)} {int(tool == 'inset')}"]
            request.extend(" ".join(map(str, p)) for p in points)
            request.extend(" ".join(map(str, [len(f), *f])) for f in faces)
            request.append(" ".join(map(str, ids)))
            proc = subprocess.run([program, "--region"], input="\n".join(request)+"\n",
                                  text=True, capture_output=True)
            if proc.returncode:
                errors.append((label, proc.stderr[-120:]))
                continue
            rows = iter(proc.stdout.splitlines())
            nv, nf = map(int, next(rows).split())
            vertices = [tuple(map(float, next(rows).split())) for _ in range(nv)]
            actual = [list(map(int, next(rows).split())) for _ in range(nf)]
            if any(len(p) != 3 or not all(map(math.isfinite, p)) for p in vertices):
                errors.append((label, "invalid coordinates"))
                continue
            if plot:
                panels[label] = ((points, [faces[i] for i in ids]), (coords, polygons), (vertices, actual))
            if (nv, nf) != (len(coords), len(polygons)):
                if (tool == "extrude" and name in {"grid-239", "grid-431", "grid-491", "grid-494"}
                        and split_spoke(vertices, actual, coords, polygons)):
                    separated.append(label)
                else:
                    errors.append((label, "vertices/faces", (nv, nf), (len(coords), len(polygons))))
                continue
            same, deviation = match(vertices, actual, coords, polygons)
            if not same:
                errors.append((label, "coordinate or directed loop mismatch", deviation))
            else:
                peak = max(peak, deviation)
                complete[tool] += 1
    print("Blender", data["blender"], "matched", dict(complete), "peak", peak)
    print("Non-manifold Blender spokes split", len(separated), *separated)
    print("Unexpected differences", len(errors))
    for error in errors:
        print(*error)
    if plot and not errors:
        diagram(plot, panels, data["blender"])
    return int(bool(errors))


if __name__ == "__main__":
    default = Path(__file__).with_name("face-offset-reference.json.gz")
    if "--" in sys.argv:
        capture(Path(sys.argv[sys.argv.index("--") + 1]))
    else:
        import argparse
        parser = argparse.ArgumentParser(description=__doc__)
        parser.add_argument("program", type=Path)
        parser.add_argument("fixture", type=Path, nargs="?", default=default)
        parser.add_argument("--plot", type=Path, help="Write a side-by-side SVG after verification")
        args = parser.parse_args()
        sys.exit(run(args.program.resolve(), args.fixture, args.plot))

