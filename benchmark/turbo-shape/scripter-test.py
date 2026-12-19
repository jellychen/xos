"""Exercise the embedded packages and the actual compiled component selection."""

from importlib import import_module
from math import isclose, isfinite
from tempfile import TemporaryDirectory

import turbo_shape as ts

if not __debug__:
    raise RuntimeError("Python assertions must be enabled for the modeling tests")


def rejects(error, call, *args, **kwargs):
    """Require the expected Python error, never an empty or partial result."""
    try:
        call(*args, **kwargs)
    except error:
        return
    raise AssertionError(f"{call} accepted invalid input")


def near(value, reference):
    """Allow float storage error while testing analytically known solids."""
    assert isclose(value, reference, rel_tol=1e-5, abs_tol=1e-6), (value, reference)


def geometry(mesh):
    """Compare exact positions, directed rings and edge numbering after rollback."""
    return ts.surface.positions(mesh), ts.surface.faces(mesh), ts.surface.edges(mesh)


def check_packages():
    """Compare imports against the build configuration supplied by the C++ host."""
    if "expected_modules" in globals():
        enabled = set(expected_modules.split(","))
        assert set(ts.__all__) == {name.split(".")[0] for name in enabled}
        if "surface" in enabled:
            assert hasattr(ts.surface, "modifier") == ("surface.modifier" in enabled)
            assert hasattr(ts.surface, "boolean") == ("boolean" in enabled)
        if "tris" in enabled:
            assert hasattr(ts.tris, "quadrangulate") == ("bvh" in enabled)
    for name in ts.__all__:
        assert import_module("turbo_shape." + name) is getattr(ts, name)
    rejects(TypeError, ts.base.dot, [0], [1, 2, 3])
    rejects(TypeError, ts.base.distance, (0, 0, 0), (0, 0, float("nan")))


# An outward-oriented reference box also works without the soup component.
points = [
    (-1, -1, -1), (1, -1, -1), (1, 1, -1), (-1, 1, -1),
    (-1, -1, 1), (1, -1, 1), (1, 1, 1), (-1, 1, 1),
]
faces = [
    [3, 2, 1, 0], [2, 6, 5, 1], [5, 6, 7, 4],
    [0, 4, 7, 3], [3, 7, 6, 2], [1, 5, 4, 0],
]
seams = sorted({tuple(sorted((i, j))) for ring in faces for i, j in zip(ring, ring[1:] + ring[:1])})


def check_buffers():
    """Use raw geometry even if all the high-level representations are disabled."""
    if hasattr(ts, "tessellation"):
        tri = ts.tessellation.triangulate
        assert len(tri(points[:4], checked=True)) == 2
        assert len(tri([points[i] for i in (0, 2, 1, 3)])) == 2
        rejects(TypeError, tri, points[:2])
    if hasattr(ts, "subdivision"):
        vertices, rings = ts.subdivision.refine(points, faces)
        assert (len(vertices), len(rings)) == (26, 24)
        assert all(len(set(ring)) == 4 and max(ring) < 26 for ring in rings)
        rejects(IndexError, ts.subdivision.refine, points, [[0, 1, 8]])
    if hasattr(ts, "unfold"):
        uv = ts.unfold.solve(points, faces, seams=seams)
        assert len(uv) == 24 and all(isfinite(v) for pair in uv for v in pair)
        rejects(IndexError, ts.unfold.solve, points, faces, seams=[(0, 8)])
    if hasattr(ts, "bvh"):
        bvh = ts.bvh
        hull = bvh.convex_hull(points)
        vertices, triangles = bvh.hull_data(hull)
        assert len(vertices) == hull.vertex_count == 8
        assert len(triangles) == hull.face_count == 12
        tree = bvh.build(vertices, triangles)
        assert bvh.closest(tree, (0, 0, 3)) == (0, 0, 1)
        assert bvh.intersect(tree, (0, 0, 3), (0, 0, -1)) == (0, 0, 1)
        assert bvh.intersect(tree, (0, 0, 3), (0, 0, 1)) is None
        rejects(TypeError, bvh.intersect, tree, (0, 0, 0), (0, 0, 0))
    if hasattr(ts, "voxels"):
        v = ts.voxels
        grid = v.from_data(points, faces, 0.25)
        assert not v.offset(grid, 0.1).empty and not v.smooth(grid).empty
        assert not v.union(grid, grid).empty and not v.intersection(grid, grid).empty
        assert not grid.empty
        rejects(TypeError, v.from_data, points, faces, 0)


def check_polygons():
    """Validate constructors, packed UV transport, binary input and file I/O."""
    from turbo_shape import soup
    from turbo_shape.soup import io

    box = soup.from_data(points, faces, corner_uv=None)
    assert not box.has_uv and soup.faces(box) == faces and soup.vertices(box) == points
    assert soup.faces(soup.copy(box)) == faces
    for item in (soup.cube(2), soup.sphere(), soup.cylinder(1, 2), soup.cone(1, 2),
                 soup.torus(1, 0.25, 16, 8)):
        assert soup.is_embedded(item) and item.is_manifold(True)
        for fmt in ("obj", "stl", "glb", "3mf"):
            data = io.dumps(item, fmt)
            assert isinstance(data, bytes)
            assert io.loads(data, format=fmt).is_manifold(True), fmt
    with TemporaryDirectory() as directory:
        name = directory + "/测试.obj"
        io.save(box, name)
        assert soup.faces(io.load(name)) == faces

    rejects(TypeError, soup.cube, 1, width=2)
    rejects(TypeError, soup.cube, other=1)
    rejects(TypeError, soup.cube, 1, 2, 3, 4)
    rejects(OverflowError, soup.sphere, slices=-1)
    rejects(TypeError, soup.vertices, None)
    rejects(TypeError, soup.from_data, points, faces, corner_uv=[(0, 0)])
    rejects(TypeError, soup.from_data, points, faces[:-1])
    rejects(TypeError, io.load, "invalid\0.obj")
    rejects(TypeError, io.dumps, box, "unknown")

    if hasattr(ts, "lathe"):
        tube = ts.lathe.tube([(0, 0, 0), (0, 0, 2)], 0.25, rounding=(0.05, 0.1))
        assert tube.has_uv and soup.is_embedded(tube)
        profile = [(1, -1), (1, -0.33), (1, 0.33), (1, 1)]
        assert soup.is_embedded(ts.lathe.revolve(profile))
        rejects(TypeError, ts.lathe.revolve, profile[:3])
    if hasattr(ts, "subdivision"):
        assert not ts.subdivision.catmull_clark(box).has_uv
    if hasattr(ts, "unfold"):
        unwrapped = ts.unfold.unwrap(box, seams=seams)
        uv = soup.corner_uv(unwrapped)
        assert len(uv) == 24 and not box.has_uv
        assert soup.corner_uv(soup.from_data(points, faces, corner_uv=uv)) == uv
        if hasattr(ts, "subdivision"):
            child = ts.subdivision.catmull_clark(unwrapped)
            assert child.face_count == 24 and len(soup.corner_uv(child)) == 96
            assert soup.is_embedded(child) and soup.corner_uv(unwrapped) == uv


def check_surface():
    """Check each operation on a shared branch and verify failure atomicity."""
    from turbo_shape import surface as s

    box = s.cube()
    before = geometry(box)
    saved = s.snapshot(box)
    assert s.shares_state(saved, box) and s.doctor.inspect(box)["clean"]
    rejects(IndexError, s.extrude, box, [9999], 0.5)
    rejects(TypeError, s.extrude, box, [2, 2], 0.1)
    rejects(RuntimeError, s.extrude, box, [2], 0)
    rejects(RuntimeError, s.extrude, box, [2], -3)
    assert s.shares_state(saved, box) and geometry(box) == before

    for result in (s.inset(box, [2], 0.1), s.bevel(box, [0], 0.1, segments=3),
                   s.triangulate(box), s.subdivide(box), s.smooth(box, 1)):
        assert result.is_manifold(True) and s.doctor.inspect(result)["clean"]
        assert geometry(result) != before and s.shares_state(saved, box)
    assert s.commit(box, s.extrude(box, [2], 0.1))
    assert not s.shares_state(saved, box) and geometry(saved) == before
    assert s.commit(box, saved) and geometry(box) == before

    if hasattr(s, "modifier"):
        mod = s.modifier
        stack = mod.Stack()
        mod.add_translate(stack, [1, 0, 0])
        mod.add_subdivision(stack)
        assert stack.count == 2
        stack.move(0, 1)
        stack.set_enabled(0, False)
        assert not stack.is_enabled(0) and mod.preview(stack, box).face_count == 6
        stack.set_enabled(0, True)
        preview = mod.preview(stack, box)
        assert preview.face_count == 24 and s.shares_state(box, saved)
        assert mod.apply(stack, box) and geometry(box) == geometry(preview)
        assert stack.count == 0 and s.commit(box, saved) and geometry(box) == before
        mod.add_smooth(stack, 1)
        mod.add_triangulate(stack)
        stack.remove(0)
        assert mod.preview(stack, box).face_count == 12
        stack.clear()
        assert stack.count == 0

def check_sculpter():
    """A brush operates on the host model and owns independent history."""
    from turbo_shape import sculpter as sc, surface as s

    shape = s.quad_sphere(3)
    original = geometry(shape)
    session = sc.Session(shape)
    initial = sc.snapshot(session)
    assert initial.valid and "Draw" in sc.presets()
    rejects(TypeError, sc.stroke, session, "Missing", [(0, 0, 1)], 0.5)
    assert sc.stroke(session, "Draw", [(0, 0, 1)], 0.5, strength=0.05,
                     normal=(0, 0, 1), mirror=(True, False, False))
    changed = geometry(shape)
    assert changed != original and s.doctor.inspect(shape)["clean"]
    assert geometry(sc.preview(session)) == changed
    assert session.undo() and geometry(shape) == original
    assert session.redo() and geometry(shape) == changed
    assert sc.rollback(session, initial) and geometry(shape) == original


def check_triangles():
    """Exercise nonmanifold analysis, strict repairs, face limits and preview reuse."""
    from turbo_shape import soup, tris

    triangle = tris.from_soup(soup.cube(2))
    assert tris.inspect(triangle)["closed"] and triangle.index_count == 36
    indices = tris.indices(triangle)
    rings = [indices[i:i + 3] for i in range(0, len(indices), 3)]
    copy = tris.from_data(tris.vertices(triangle), rings)
    assert tris.indices(copy) == indices and copy.is_manifold(True)
    for result in (tris.repair(copy), tris.split(copy)):
        assert soup.is_embedded(tris.to_soup(result))
    bad = tris.from_data(points, rings + [rings[0]])
    assert not bad.is_manifold(True) and tris.inspect(bad)["non_manifold_edges"]
    rejects(TypeError, tris.from_data, points, [[0, 0, 1]])
    if hasattr(tris, "quadrangulate"):
        cache = tris.QuadPreview()
        for _ in range(2):
            result = tris.quadrangulate(triangle, preview=cache, report=True)
            assert result["automatic"] and result["watertight"] and result["faces"] == 6
            near(result["volume_error"], 0)
            assert all(len(face) == 4 for face in soup.faces(result["mesh"]))
        rejects(RuntimeError, tris.quadrangulate, triangle, max_faces=1, preview=cache)
        limited = tris.quadrangulate(triangle, max_faces=100, preview=cache)
        assert 6 <= limited.face_count <= 100 and soup.is_embedded(limited)
        cache.clear()
        assert tris.indices(triangle) == indices


def check_boolean():
    """Test two native paths against independent volumes and empty set identities."""
    from turbo_shape import boolean as b

    left = b.box((-1, -1, -1), (1, 1, 1))
    right = b.box((0, -1, -1), (2, 1, 1))
    assert b.difference(left, left).empty
    rejects(TypeError, b.box, (1, 0, 0), (0, 1, 1))
    for op, volume in (("union", 12), ("intersection", 4), ("difference", 4)):
        out = getattr(b, op)(left, right)
        assert not out.empty
        if hasattr(ts, "surface") and hasattr(ts, "convert"):
            from turbo_shape import convert as c, surface as s

            a = c.solid_to_surface(left)
            z = c.solid_to_surface(right)
            near(s.volume(c.solid_to_surface(out)), volume)
            candidate = getattr(s.boolean, op)(a, z)
            assert s.doctor.inspect(candidate)["clean"]
            near(s.volume(candidate), volume)
            near(s.volume(a), 8)
            assert s.boolean.difference(a, a).empty


def crossed_boxes():
    """Build two disconnected intersection groups with known overlap volumes."""
    lines = []
    shifts = [(0, 0, 0), (1, 0.2, 0.3), (6, 0, 0), (7, 0.2, 0.3)]
    for i, (dx, dy, dz) in enumerate(shifts):
        lines.extend(f"v {x + dx} {y + dy} {z + dz}" for x, y, z in points)
        lines.extend("f " + " ".join(str(v + 1 + i * 8) for v in ring) for ring in faces)
    return ts.soup.io.loads(("\n".join(lines) + "\n").encode(), format="obj")


def check_uv_transfer():
    """Corner charts follow the vertex at each corner, including rotated face rings."""
    from turbo_shape import convert, soup, surface

    def by_corner(model):
        uv = iter(soup.corner_uv(model))
        return {(i, v): next(uv) for i, ring in enumerate(soup.faces(model)) for v in ring}

    vertices = [(i, -i) for i in range(8)]
    corners = [(i, 1 + i) for i in range(24)]
    rejects(TypeError, soup.from_data, points, faces, vertex_uv=vertices[:-1])
    control = soup.from_data(points, faces, vertex_uv=vertices, corner_uv=corners)
    mesh = convert.soup_to_surface(control)
    saved = surface.snapshot(mesh)
    copied = convert.surface_to_soup(mesh)
    assert soup.vertex_uv(copied) == vertices and by_corner(copied) == by_corner(control)
    assert surface.commit(mesh, surface.subdivide(mesh))
    child = convert.surface_to_soup(mesh)
    assert len(soup.vertex_uv(child)) == 26 and len(soup.corner_uv(child)) == 96
    for u, v in soup.corner_uv(child):
        near(v - u, 1)
    assert surface.commit(mesh, saved)
    restored = convert.surface_to_soup(mesh)
    assert soup.vertex_uv(restored) == vertices and by_corner(restored) == by_corner(control)


def check_edits():
    """Verify cut volumes, boundary ownership and grouped geometric intersections."""
    from turbo_shape import convert as c, soup, surface as s
    from turbo_shape.surface import doctor

    source = soup.cube(2)
    box = c.soup_to_surface(source)
    before = geometry(box)
    near(s.area(box), 24)
    near(s.volume(box), 8)
    near(s.volume(s.extrude(box, [2], 0.5)), 10)
    near(s.volume(s.bisect(box, (0, 0, 0), (0, 0, 1), keep="positive")), 4)
    wire = [(-2, 0, 2), (2, 0, 2)]
    for result in (s.cut(box, [(-1, 0, 1), (1, 0, 1)]),
                   s.project(box, wire, (0, 0, -1), through=True),
                   s.project(box, wire, (0, 0, 5), perspective=True)):
        assert result.face_count > 6 and s.is_embedded(result)
        near(s.volume(result), 8)
    open_box = soup.from_data(points, faces[:-1], closed=False)
    rim = c.soup_to_surface(open_box, closed=False)
    assert not s.commit(box, rim) and geometry(box) == before
    assert len(doctor.inspect(rim)["open_halfedges"]) == 4
    repaired = doctor.repair(rim)
    assert doctor.inspect(repaired)["clean"] and not doctor.is_watertight(rim)
    near(s.volume(repaired), 8)

    imported = crossed_boxes()
    rejects(TypeError, c.soup_to_surface, imported)
    groups = doctor.inspect_soup(imported)["intersections"]
    assert len(groups) == 2 and set(groups[0]["faces"]).isdisjoint(groups[1]["faces"])
    for group in groups:
        assert {f for pair in group["pairs"] for f in pair} == set(group["faces"])
    fixed = doctor.repair_soup(imported)
    assert doctor.inspect(fixed)["clean"] and not soup.is_embedded(imported)
    near(s.volume(fixed), 2 * (16 - 1.8 * 1.7))
    assert doctor.inspect_soup(imported)["intersections"] == groups


def check_conversions():
    """Exercise every available representation pair with an independent source box."""
    from turbo_shape import convert

    inputs = {}
    if hasattr(ts, "soup"):
        inputs["soup"] = ts.soup.cube(2)
    if hasattr(ts, "surface"):
        inputs["surface"] = ts.surface.cube()
    if hasattr(ts, "boolean"):
        inputs["solid"] = ts.boolean.box((-1, -1, -1), (1, 1, 1))
    if hasattr(ts, "bvh"):
        inputs["hull"] = ts.bvh.convex_hull(points)
    if hasattr(ts, "voxels"):
        inputs["voxels"] = ts.voxels.from_data(points, faces, 0.25)
    for operation in dir(convert):
        if "_to_" not in operation:
            continue
        source, dest = operation.split("_to_")
        extra = (0.25,) if dest == "voxels" else ()
        out = getattr(convert, operation)(inputs[source], *extra)
        if dest == "bvh":
            assert ts.bvh.closest(out, (0, 0, 3)) is not None
        elif dest == "surface":
            assert ts.surface.doctor.inspect(out)["clean"]
        elif dest == "soup":
            assert ts.soup.is_embedded(out)
        elif dest == "hull":
            assert out.face_count >= 4
        else:
            assert not out.empty


check_packages()
check_buffers()
if "soup" in ts.__all__:
    check_polygons()
if "surface" in ts.__all__:
    check_surface()
if "sculpter" in ts.__all__:
    check_sculpter()
if "tris" in ts.__all__:
    check_triangles()
if "boolean" in ts.__all__:
    check_boolean()
if "convert" in ts.__all__:
    check_conversions()
    if {"soup", "surface"}.issubset(ts.__all__):
        check_uv_transfer()
        check_edits()
