"""Compare control edits and evaluated oriented face loops with the native Blender Mirror modifier."""

import gzip
import json
import math
from pathlib import Path
import subprocess
import sys

PLAIN = "--plain" in sys.argv
PRISMS = "--prisms" in sys.argv
if PLAIN and PRISMS:
    raise ValueError("Select one reference set at a time")
NAME = "mirror-plain" if PLAIN else "mirror-prisms" if PRISMS else "mirror-reference"
FIXTURE = Path(__file__).with_name(NAME + ".json.gz")


def cases():
    """Generate complete and open boxes with every nonempty combination of active planes."""
    rings = [(0, 3, 2, 1), (0, 1, 5, 4), (1, 2, 6, 5),
             (2, 3, 7, 6), (3, 0, 4, 7), (4, 5, 6, 7)]
    for mask in range(1, 8):
        axes = [bool(mask & (1 << i)) for i in range(3)]
        for seed in range(4):
            length = [1 + (seed + i) / 4 for i in range(3)]
            pts = [(x, y, z) for z in (0, 1) for x, y in ((0, 0), (1, 0), (1, 1), (0, 1))]
            def box(bisect):
                return [[length[i] if p[i] else (-.75 if bisect or not axes[i] else 0.)
                         for i in range(3)] for p in pts]
            faces = [r for j, r in enumerate(rings)
                     if j not in [n for i, n in enumerate([4, 1, 0]) if axes[i]]]
            used = sorted({v for r in faces for v in r})
            shell = dict(axes=axes, vertices=[box(False)[i] for i in used],
                         faces=[[used.index(i) for i in r] for r in faces])
            yield dict(shell, op="mirror")
            yield dict(axes=axes, op="bisect", flip=bool(seed % 2),
                       vertices=box(True), faces=rings)
            for direction, top in enumerate((2, 3, 5)):
                if not any(enabled and i != direction for i, enabled in enumerate(axes)):
                    continue
                face = faces.index(rings[top])
                inset = .125 + .03125 * seed
                for boundary in (False, True):
                    yield dict(shell, op="inset", face=face, clip=True,
                               amount=inset, boundary=boundary)
                for clip in (False, True):
                    yield dict(shell, op="extrude", face=face, clip=clip,
                               delta=[.5 if i == direction else 0. for i in range(3)])
                delta = [.375 if i == direction else 0. for i in range(3)]
                yield dict(shell, op="chain", clip=True, face=face, amount=inset, delta=delta)
                quad = shell["faces"][face]
                pair = [f for j, f in enumerate(shell["faces"]) if j != face]
                first = len(pair)
                pair.extend([quad[:3], [quad[0], quad[2], quad[3]]])
                for op in ("inset", "extrude"):
                    yield dict(shell, op=op, clip=True, face=first, multi=True, faces=pair,
                               amount=inset, delta=delta)
    for axis in range(3):
        for x, dx in [(0., .25), (.25, -.5), (.25, -.125), (.00075, .25), (.25, -.24975)]:
            for clip in (False, True):
                points = []
                for u, v in [(x, 0), (1., 0), (1., 1), (x, 1)]:
                    p = [0., 0., 0.]
                    p[axis], p[(axis+1) % 3] = u, v
                    points.append(p)
                d = [0., 0., 0.]
                d[axis], d[(axis+1) % 3] = dx, .125
                yield dict(axes=[i == axis for i in range(3)], op="edit", vertices=points,
                           faces=[[0, 1, 2, 3]], delta=d, clip=clip, selected=[0, 3])


def plain_cases():
    """Exercise the same edit entry points in a scene without a mirror modifier."""
    for seed in range(4):
        for count in range(3, 27):
            angles = [2 * math.pi * (k + seed / 8) / count for k in range(count)]
            xy = [((1 + seed * .25) * math.cos(a) + .125 * math.sin(a), math.sin(a))
                  for a in angles]
            base = list(range(count))
            top = [v + count for v in base]
            faces = [base[::-1], top]
            for v in base:
                w = (v + 1) % count
                faces.append([v, w, w + count, v + count])
            vertices = [[x, y, z] for z in (-.5, 1 + seed / 4) for x, y in xy]
            for op in ("inset", "extrude", "chain"):
                yield dict(op=op, axes=[False] * 3, vertices=vertices, faces=faces, face=1,
                           amount=.0625 + seed / 128, delta=[0., 0., .125 + seed / 32])
            yield dict(op="edit", axes=[False] * 3, selected=[0, 3], faces=[[0, 1, 2, 3]],
                       vertices=[[0, 0, 0], [1, 0, 0], [1, 1, 0], [0, 1, 0]],
                       delta=[-.125 * (seed + 1), count / 128, 0.])


def prism_cases():
    """Mirror prism walls whose normals vary continuously in the selected object's plane."""
    for n in range(3, 33):
        for axis in range(3):
            for sign in (-1, 1):
                def point(a, b, c):
                    xyz = [0.] * 3
                    xyz[(axis + 1) % 3], xyz[(axis + 2) % 3], xyz[axis] = a, b, c
                    return xyz

                angles = [(j + .125 * axis) * math.tau / n for j in range(n)]
                radius = 1. + (n % 5) / 8
                ring = [(radius * math.cos(t) + .25 * math.sin(t), sign * math.sin(t))
                        for t in angles]
                h = 1. + (n % 7) / 8
                vertices = [point(x, y, z) for z in (0., h * sign) for x, y in ring]
                faces = [[i, (i + 1) % n, (i + 1) % n + n, i + n] for i in range(n)]
                faces.append(list(range(n, 2 * n)))
                face = (n // 3 + axis + sign) % n
                a, b = ring[face], ring[(face + 1) % n]
                step = sign * .125 / math.dist(a, b)
                delta = point((b[1] - a[1]) * step, (a[0] - b[0]) * step, 0.)
                for op in ("inset", "extrude", "chain"):
                    yield dict(op=op, axes=[i == axis for i in range(3)], vertices=vertices,
                               faces=faces, face=face, amount=.03125, delta=delta, clip=True)


def geometry(mesh):
    """Preserve winding and original positions. Count topologically unpaired edges separately."""
    import bmesh
    bm = bmesh.new()
    bm.from_mesh(mesh)
    invalid = any(not v.is_manifold for v in bm.verts) or any(
        not (e.is_boundary or (e.is_manifold and e.is_contiguous)) for e in bm.edges)
    bm.free()
    return dict(vertices=[list(v.co) for v in mesh.vertices], edges=len(mesh.edges),
                faces=[list(f.vertices) for f in mesh.polygons], invalid=invalid)


def capture():
    """Run genuine edit-mode operators on disposable meshes in a factory-startup process."""
    import bpy
    import bmesh
    if not bpy.app.background or "--factory-startup" not in sys.argv or bpy.data.filepath:
        raise ValueError("Requires an isolated background process")
    data = dict(blender=bpy.app.version_string, cases=[])
    ctx = bpy.context
    bpy.ops.object.select_all(action='DESELECT')
    samples = plain_cases if PLAIN else prism_cases if PRISMS else cases
    for sample in samples():
        mesh = bpy.data.meshes.new("Mirror control")
        mesh.from_pydata(sample["vertices"], [], sample["faces"])
        obj = bpy.data.objects.new("Cage", mesh)
        ctx.collection.objects.link(obj)
        ctx.view_layer.objects.active = obj
        obj.select_set(True)
        if not PLAIN:
            m = obj.modifiers.new("Mirror", "MIRROR")
            m.use_axis = sample["axes"]
            m.use_bisect_axis = [sample["op"] == "bisect"] * 3
            m.use_bisect_flip_axis = [sample.get("flip", False)] * 3
            m.use_mirror_merge = True
            m.merge_threshold = .001
            m.use_clip = sample.get("clip", False)
        op = sample["op"]
        if op in ("edit", "inset", "extrude", "chain"):
            bpy.ops.object.mode_set(mode='EDIT')
            bpy.ops.mesh.select_mode(type='VERT' if op == 'edit' else 'FACE')
            bpy.ops.mesh.select_all(action='DESELECT')
            bm = bmesh.from_edit_mesh(mesh)
            bm.faces.ensure_lookup_table()
            bm.verts.ensure_lookup_table()
            if op == "edit":
                for i in sample["selected"]:
                    bm.verts[i].select_set(True)
            else:
                bm.faces[sample["face"]].select_set(True)
                if sample.get("multi"):
                    bm.faces[sample["face"] + 1].select_set(True)
                bm.faces.active = bm.faces[sample["face"]]
            bmesh.update_edit_mesh(mesh)
            if op in ("inset", "chain"):
                result = bpy.ops.mesh.inset(use_boundary=sample.get("boundary", False), use_even_offset=True,
                                            thickness=sample["amount"], depth=0., use_individual=False)
                if "FINISHED" not in result:
                    raise ValueError((sample, result))
            if op in ("extrude", "chain"):
                result = bpy.ops.mesh.extrude_region_move(
                    TRANSFORM_OT_translate={"value": sample["delta"], "orient_type": 'GLOBAL'})
            elif op == "edit":
                result = bpy.ops.transform.translate(value=sample["delta"], orient_type='GLOBAL')
            if "FINISHED" not in result:
                raise ValueError((sample, result))
            bpy.ops.object.mode_set(mode='OBJECT')
        control = geometry(mesh)
        evaluated = obj.evaluated_get(ctx.evaluated_depsgraph_get())
        result = geometry(evaluated.to_mesh())
        evaluated.to_mesh_clear()
        data["cases"].append([sample, control, result])
        bpy.data.objects.remove(obj, do_unlink=True)
        bpy.data.meshes.remove(mesh)
    FIXTURE.write_bytes(gzip.compress(json.dumps(data, separators=(",", ":")).encode(), mtime=0))
    print(f"Blender {data['blender']}, {len(data['cases'])} cases, {FIXTURE.name}")


def read(line):
    """Decode every vertex and oriented polygon of a checked C++ output."""
    if line == "rejected":
        return None
    tokens = iter(line.split())
    n, e, f = (int(next(tokens)) for _ in range(3))
    positions = [tuple(float(next(tokens)) for _ in range(3)) for _ in range(n)]
    faces = [[int(next(tokens)) for _ in range(int(next(tokens)))] for _ in range(f)]
    if list(tokens):
        raise ValueError("Extra geometry data")
    return dict(vertices=positions, edges=e, faces=faces)


def canonical(loop):
    """Retain winding while ignoring the first side of an oriented ring."""
    index = loop.index(min(loop))
    return loop[index:] + loop[:index]


def check(actual, expected):
    """Match vertices bijectively, then compare every oriented loop and edge count."""
    if actual is None:
        raise ValueError("rejected")
    vertices = expected["vertices"]
    counts = lambda x: (len(x["vertices"]), x["edges"], len(x["faces"]))
    if counts(expected) != counts(actual):
        raise ValueError((counts(expected), counts(actual)))
    peak = 0
    mapping = []
    for p in actual["vertices"]:
        d, index = min((math.dist(p, q), i) for i, q in enumerate(vertices))
        mapping.append(index)
        peak = max(peak, d)
    if peak > 2e-6 or len(set(mapping)) != len(vertices):
        raise ValueError(("positions", peak))
    rings = [canonical([mapping[i] for i in face]) for face in actual["faces"]]
    if sorted(rings) != sorted(map(canonical, expected["faces"])):
        raise ValueError("oriented rings")
    return peak


def exterior(sample, result):
    """Remove only polygons wholly on an active seam of a non-manifold Blender extrusion."""
    def seam(face):
        return any(active and all(abs(result["vertices"][v][i]) < 1e-7 for v in face)
                   for i, active in enumerate(sample["axes"]))

    faces = [face for face in result["faces"] if not seam(face)]
    if len(faces) == len(result["faces"]):
        raise ValueError("Missing expected internal wall")
    edges = {tuple(sorted((i, j))) for face in faces for i, j in zip(face, face[1:] + face[:1])}
    # Intersections of two removed walls may leave a vertex used by no exterior polygon.
    used = sorted({i for face in faces for i in face})
    remap = {v: i for i, v in enumerate(used)}
    return dict(vertices=[result["vertices"][v] for v in used], edges=len(edges),
                faces=[[remap[v] for v in face] for face in faces])


def constrained_inset(sample, cage, output):
    """Project only original open seam corners back onto their own axis after a torn inset."""
    control = [p[:] for p in cage["vertices"]]
    moved = {}
    for index in [sample["face"], sample["face"] + 1]:
        if sample["faces"][index] != cage["faces"][index]:
            raise ValueError("Reference reordered the selected face")
        for v in sample["faces"][index]:
            for axis, active in enumerate(sample["axes"]):
                if active and sample["vertices"][v][axis] == 0 and cage["vertices"][v][axis] != 0:
                    moved.setdefault(tuple(map(abs, cage["vertices"][v])), set()).add(axis)
                    control[v][axis] = 0
    if not moved:
        raise ValueError("No detached endpoint")
    vertices = []
    ids = []
    for p in output["vertices"]:
        projected = p[:]
        for axis in moved.get(tuple(map(abs, p)), set()):
            projected[axis] = 0
        if projected not in vertices:
            vertices.append(projected)
        ids.append(vertices.index(projected))
    faces = [[ids[i] for i in loop] for loop in output["faces"]]
    edges = {tuple(sorted((a, b))) for f in faces for a, b in zip(f, f[1:] + f[:1])}
    return dict(cage, vertices=control), dict(vertices=vertices, faces=faces, edges=len(edges))


def unpaired(result):
    """Check edge incidence even when the reference allows open boundary loops."""
    counts = {}
    for face in result["faces"]:
        for a, b in zip(face, face[1:] + face[:1]):
            edge = tuple(sorted((a, b)))
            counts[edge] = counts.get(edge, 0) + 1
    return any(value != 2 for value in counts.values())


def verify(program):
    """Keep exact matches, invalid reference walls and overlapping sheets in separate counts."""
    fixture = json.loads(gzip.decompress(FIXTURE.read_bytes()))
    lines = []
    for s, _, _ in fixture["cases"]:
        mask = sum(1 << i for i, active in enumerate(s["axes"]) if active)
        mode = ["mirror", "bisect", "edit", "inset", "extrude", "chain"].index(s["op"])
        if s.get("multi"):
            mode += 3
        values = [len(s["vertices"]), len(s["faces"]), mask, mode, s.get("face", 0),
                  int(s.get("flip", 0)), int(s.get("clip", 0)), int(s.get("boundary", 0)),
                  s.get("amount", 0), *s.get("delta", [0]*3)]
        for p in s["vertices"]:
            values.extend(p)
        for f in s["faces"]:
            values.extend([len(f), *f])
        lines.append(" ".join(map(str, values)))
    action = "editor-reference" if PLAIN or "--editor" in sys.argv else "reference"
    result = subprocess.check_output([program, action], input="\n".join(lines)+"\n", text=True)
    rows = iter(result.splitlines())
    peak = 0
    exact = repaired = pinned = rejected = 0
    errors = []
    for i, (s, cage, output) in enumerate(fixture["cases"]):
        actual, reflected = read(next(rows)), read(next(rows))
        try:
            # A single planar quad crossing its mirror axis overlaps its copy over positive area.
            if s["op"] == "edit" and not PLAIN:
                axis = s["axes"].index(True)
                distances = [p[axis] for p in cage["vertices"]]
                if min(distances) < 0 < max(distances):
                    if reflected is not None:
                        raise ValueError("Committed overlapping planar copies")
                    check(actual, dict(vertices=s["vertices"], faces=s["faces"], edges=4))
                    rejected += 1
                    continue
            if s["op"] != "edit" and (not reflected or unpaired(reflected)):
                raise ValueError("Output is not a closed solid")
            if s.get("multi") and s["op"] == "inset" and unpaired(output):
                control, sealed = constrained_inset(s, cage, output)
                peak = max(peak, check(actual, control), check(reflected, sealed))
                pinned += 1
                continue
            peak = max(peak, check(actual, cage))
            if output["invalid"]:
                if s["op"] != "extrude" or s["clip"]:
                    raise ValueError("Unexpected unsafe Blender output")
                peak = max(peak, check(reflected, exterior(s, output)))
                repaired += 1
            else:
                peak = max(peak, check(reflected, output))
                exact += 1
        except ValueError as error:
            errors.append((i, s["op"], s.get("clip"), str(error)))
    if next(rows, None) is not None:
        raise ValueError("Unexpected trailing output")
    label = "without mirror" if PLAIN else "Mirror prisms" if PRISMS else "Mirror"
    print(f"Blender {fixture['blender']} {label}, {exact} matched controls and evaluated meshes, "
          f"{repaired} matched exterior after inner wall removal, {pinned} pinned torn insets, "
          f"{rejected} overlap rollbacks, "
          f"peak distance {peak:.8g}, {len(errors)} unexpected differences")
    if errors:
        raise ValueError(errors[:10])
    if "--strict" in sys.argv and exact != len(lines):
        raise ValueError("Raw Blender parity excludes non-manifold, torn or overlapping references")


if __name__ == "__main__":
    if "--capture" in sys.argv:
        capture()
    else:
        verify(sys.argv[1])
