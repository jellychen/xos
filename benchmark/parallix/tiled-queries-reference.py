"""Trace canonical and deprecated tiled Warp queries and their primitive multiplicities."""
import io
import csv
from pathlib import Path
import sys

import numpy as np
import warp as wp
from warp._src import types
from warp._src.codegen import Adjoint
from warp._src.context import builtin_functions

PROGRAMS = (
    ("tile_bvh_query_aabb", "tile_bvh_query_next"),
    ("tile_bvh_query_ray", "tile_bvh_query_next"),
    ("tile_mesh_query_aabb", "tile_mesh_query_aabb_next"),
    ("bvh_query_aabb_tiled", "bvh_query_next_tiled"),
    ("bvh_query_ray_tiled", "bvh_query_next_tiled"),
    ("mesh_query_aabb_tiled", "mesh_query_aabb_next_tiled"),
)


def program(kind):
    """Compile one private kernel per call site, including each legacy spelling."""
    @wp.kernel(module="unique", enable_backward=False)
    def query(tree: wp.uint64, group: int, counts: wp.array2d[int], errors: wp.array[int]):
        x = float(group) * 8.0
        lo = wp.vec3(x + 0.5, 0.5, -200.0)
        hi = wp.vec3(x + 0.75, 0.75, 200.0)
        p = wp.vec3(x, 0.0, 0.0)
        d = wp.vec3(0.0, 0.0, 2.0)
        if wp.static(kind == 0):
            q = wp.tile_bvh_query_aabb(tree, lo, hi)
        elif wp.static(kind == 1):
            q = wp.tile_bvh_query_ray(tree, p, d)
        elif wp.static(kind == 2):
            q = wp.tile_mesh_query_aabb(tree, lo, hi)
        elif wp.static(kind == 3):
            q = wp.bvh_query_aabb_tiled(tree, lo, hi)
        elif wp.static(kind == 4):
            q = wp.bvh_query_ray_tiled(tree, p, d)
        else:
            q = wp.mesh_query_aabb_tiled(tree, lo, hi)
        if not wp.tile_query_valid(q):
            wp.atomic_add(errors, group, 1)
        rounds = int(0)
        while wp.tile_query_valid(q) and rounds < 135:
            if wp.static(kind < 2):
                i = wp.untile(wp.tile_bvh_query_next(q))
            elif wp.static(kind == 2):
                i = wp.untile(wp.tile_mesh_query_aabb_next(q))
            elif wp.static(kind < 5):
                i = wp.untile(wp.bvh_query_next_tiled(q))
            else:
                i = wp.untile(wp.mesh_query_aabb_next_tiled(q))
            if i >= 0:
                if i >= 133 or not wp.tile_query_valid(q):
                    wp.atomic_add(errors, group, 1)
                else:
                    wp.atomic_add(counts, group, i, 1)
            rounds += 1
        if wp.tile_query_valid(q):
            wp.atomic_add(errors, group, 1)

    return query


def check(stream, manifest):
    """Run both logical groups with their active lane counts, and trace overload choices."""
    ids = np.arange(133, dtype=np.int32)
    x = np.where(ids % 5 == 1, 8, 0)
    z = (ids + 1) * np.where(ids % 11 == 0, -1, 1)
    triangles = np.array(
        [[(a - 1, -1, h), (a + 1, -1, h), (a - 1, 1, h)] for a, h in zip(x, z, strict=True)],
        dtype=np.float32,
    )
    tree = wp.Bvh(wp.array(triangles.min(axis=1), dtype=wp.vec3), wp.array(triangles.max(axis=1), dtype=wp.vec3))
    mesh = wp.Mesh(wp.array(triangles.reshape(-1, 3), dtype=wp.vec3), wp.array(np.arange(3 * len(ids), dtype=np.int32)))
    boxes = np.stack([x == 0, x == 8])
    selected = set()
    columns = {}

    def capture(frame, event, fn):
        if (event == "return" and frame.f_code is Adjoint.resolve_func.__code__ and fn
                and "query" in fn.key):
            selected.add((fn.key, builtin_functions[fn.key].overloads.index(fn)))

    for kind, (begin, advance) in enumerate(PROGRAMS):
        handle = mesh.id if kind % 3 == 2 else tree.id
        counts = wp.zeros((2, len(ids)), dtype=int)
        errors = wp.zeros(2, dtype=int)
        kernel = program(kind)
        expected = {(begin, 0), (advance, 0), ("tile_query_valid", int(kind % 3 == 2))}
        # Warp reuses the resolved kernel across launches of different widths.
        selected.clear()
        for group, width in enumerate((64, 3)):
            previous = sys.getprofile()
            try:
                sys.setprofile(capture)
                wp.launch_tiled(kernel, dim=1, block_dim=width, inputs=[handle, group, counts, errors])
            finally:
                sys.setprofile(previous)
            if selected != expected:
                raise ValueError(f"Changed {begin} trace at width {width}: {selected}")
        hits = counts.numpy()
        np.testing.assert_array_equal(hits, (boxes & (z > 0)) if kind % 3 == 1 else boxes)
        if errors.numpy().any():
            raise ValueError(f"Invalid query state for {begin}")
        for key in sorted(expected):
            columns.setdefault(key, []).append(kind)
        print(*hits.flatten(), file=stream)
        print("Confirmed", begin, "hits", hits.sum(), flush=True)
    writer = csv.writer(manifest)
    writer.writerow(["symbol", "ordinal", "signature", "inputs", "columns"])
    for (symbol, ordinal), cols in columns.items():
        fn = builtin_functions[symbol].overloads[ordinal]
        types_used = ", ".join(f"{k}={types.type_repr(v)}" for k, v in fn.input_types.items())
        writer.writerow(["warp." + symbol, ordinal, str(fn.signature), types_used, " ".join(map(str, cols))])

@wp.kernel(enable_backward=False)
def read_mesh(handle: wp.uint64, fields: wp.array2d[float]):
    i = wp.tid()
    mesh = wp.mesh_get(handle)
    fields[i, 0] = float(mesh.indices.shape[0] // 3)
    fields[i, 1] = float(mesh.points.shape[0])
    fields[i, 2] = -1.0
    if i < mesh.indices.shape[0]:
        vertex = mesh.indices[i]
        fields[i, 2] = float(vertex)
        fields[i, 5] = mesh.points[vertex][2]
    if i < mesh.points.shape[0]:
        fields[i, 3] = mesh.points[i][2]
        fields[i, 4] = mesh.velocities[i][0]


def check_mesh():
    """Check position and velocity reads at both referenced and unused vertices."""
    points = np.array([(0, 0, 2), (1, 0, 3), (0, 1, 4), (1, 1, 5), (8, 6, 7)], dtype=np.float32)
    speeds = np.zeros_like(points)
    speeds[:, 0] = np.arange(1, 6)
    ids = np.array([2, 0, 1, 1, 3, 2], dtype=np.int32)
    for step in range(2):
        if step:
            points[1, 2] = 9
            points[4, 2] = 17
            speeds[4, 0] = -2
        mesh = wp.Mesh(wp.array(points, dtype=wp.vec3), wp.array(ids), velocities=wp.array(speeds, dtype=wp.vec3))
        fields = wp.zeros((7, 6), dtype=float)
        wp.launch(read_mesh, dim=7, inputs=[mesh.id, fields])
        expected = np.zeros((7, 6), dtype=np.float32)
        expected[:, :3] = [2, 5, -1]
        expected[:6, 2] = ids
        expected[:5, 3] = points[:, 2]
        expected[:5, 4] = speeds[:, 0]
        expected[:6, 5] = points[ids, 2]
        np.testing.assert_array_equal(fields.numpy(), expected)
    print("Checked 84 Warp mesh fields")


if __name__ == "__main__":
    if wp.__version__ != "1.20.1":
        raise RuntimeError("Expected Warp 1.20.1")
    wp.config.cache_kernels = False
    stream, manifest = io.StringIO(), io.StringIO(newline="")
    with wp.ScopedDevice("cpu"):
        check(stream, manifest)
        check_mesh()
    root = Path(__file__).resolve().parent
    for name, contents in (("tiled-queries-reference.txt", stream), ("tiled-queries-samples.csv", manifest)):
        if (root / name).read_bytes() != contents.getvalue().encode("ascii"):
            raise ValueError(f"Changed Warp traversal results or overloads in {name}")
    print("Verified 12 tiled query registrations and 1596 primitive counts")
