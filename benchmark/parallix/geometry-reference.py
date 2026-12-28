"""Generate geometric query sets and classifications with NVIDIA Warp 1.20.1."""

import argparse
from pathlib import Path
import runpy

import numpy as np
import warp as wp


@wp.kernel
def traverse(
    boxes: wp.uint64,
    mesh: wp.uint64,
    origins: wp.array[wp.vec3],
    directions: wp.array[wp.vec3],
    radii: wp.array[float],
    bounds: wp.array[float],
    groups: wp.array[int],
    result: wp.array2d[int],
):
    i = wp.tid()
    p = origins[i]
    d = directions[i]
    radius = radii[i]
    h = wp.vec3(wp.max(radius, 0.0))
    limit = bounds[i]
    j = int(-1)
    box = wp.bvh_query_aabb(boxes, p - h, p + h)
    while wp.bvh_query_next(box, j):
        result[i, 0] += 1 << j
    sphere = wp.bvh_query_sphere(boxes, p, radius)
    while wp.bvh_query_next(sphere, j):
        result[i, 1] += 1 << j
    ray = wp.bvh_query_ray(boxes, p, d)
    while wp.bvh_query_next(ray, j, limit):
        result[i, 2] += 1 << j
    capsule = wp.bvh_query_capsule(boxes, p, d, radius)
    while wp.bvh_query_next(capsule, j, limit):
        result[i, 3] += 1 << j
    root = wp.bvh_get_group_root(boxes, groups[i])
    subset = wp.bvh_query_aabb(boxes, wp.vec3(-20.0), wp.vec3(20.0), root)
    while wp.bvh_query_next(subset, j):
        result[i, 4] += 1 << j
    faces = wp.mesh_query_aabb(mesh, p - h, p + h)
    while wp.mesh_query_aabb_next(faces, j):
        result[i, 5] += 1 << j
    contact = wp.mesh_query_sphere(mesh, p, radius)
    while wp.mesh_query_next(contact, j):
        result[i, 6] += 1 << j
    face_root = wp.mesh_get_group_root(mesh, groups[i])
    subset_ray = wp.bvh_query_ray(wp.mesh_get_bvh(mesh), p, d, face_root)
    while wp.bvh_query_next(subset_ray, j):
        result[i, 7] += 1 << j
    closest = wp.mesh_query_ray(mesh, p, d, 10.0, face_root)
    result[i, 8] = closest.face + 1 if closest.result else 0
    result[i, 9] = int(wp.mesh_query_ray_anyhit(mesh, p, d, 10.0, face_root))
    result[i, 10] = wp.mesh_query_ray_count_intersections(mesh, p, d, face_root)


@wp.kernel
def intersect(triangles: wp.array2d[wp.vec3], result: wp.array[int]):
    i = wp.tid()
    result[i] = wp.intersect_tri_tri(
        triangles[i, 0], triangles[i, 1], triangles[i, 2],
        triangles[i, 3], triangles[i, 4], triangles[i, 5],
    )


@wp.kernel
def classify(mesh: wp.uint64, points: wp.array[wp.vec3], result: wp.array2d[float]):
    i = wp.tid()
    p = points[i]
    normal = wp.mesh_query_point_sign_normal(mesh, p, 4.0)
    winding = wp.mesh_query_point_sign_winding_number(mesh, p, 4.0)
    result[i, 0] = normal.sign if normal.result else 0.0
    result[i, 1] = winding.sign if winding.result else 0.0
    result[i, 2] = wp.length(wp.mesh_eval_position(mesh, normal.face, normal.u, normal.v) - p) if normal.result else 4.0
    result[i, 3] = wp.length(wp.mesh_eval_position(mesh, winding.face, winding.u, winding.v) - p) if winding.result else 4.0


def generate():
    """Encode hit sets by original ID so BVH visitation order is irrelevant."""
    triangles = np.array([
        [(0, 0, 1), (2, 0, 1), (0, 2, 1)],
        [(0, 0, 3), (2, 0, 3), (0, 2, 3)],
        [(2, 0, 2), (4, 0, 2), (2, 2, 2)],
        [(-2, -2, 1), (0, -2, 1), (-2, 0, 1)],
        [(0, 0, 5), (2, 0, 5), (0, 2, 5)],
        [(3, 2, 0), (3, 2, 0), (3, 2, 4)],
        [(-1, 1, 3), (-1, 1, 3), (-1, 1, 3)],
        [(-3, -1, 2), (1, -1, 2), (-3, 3, 4)],
    ], dtype=np.float32)
    group_ids = np.array([0, 11, 0, 1234567, 11, 11, 0, 1234567], dtype=np.int32)
    groups = wp.array(group_ids)
    lower = wp.array(triangles.min(axis=1), dtype=wp.vec3)
    upper = wp.array(triangles.max(axis=1), dtype=wp.vec3)
    boxes = wp.Bvh(lower, upper, groups=groups, constructor="median")
    mesh = wp.Mesh(wp.array(triangles.reshape(-1, 3), dtype=wp.vec3),
                   wp.array(np.arange(24, dtype=np.int32)), groups=groups, bvh_constructor="median", bvh_leaf_size=1)
    cases = np.array([
        [0.5, 0.5, 0, 0, 0, 1, 1, 1, 0],
        [0.5, 0.5, 0, 0, 0, 3, 0, 1, 11],
        [1.75, 1.75, 1, 0, 0, 1, 0.25, 3, 77],
        [0.25, 0.25, 1, 0, 0, 1, -2, 1, 0],
        [2.5, 1, 0, 0, 0, 4, 0.5, 1, 11],
        [0.5, 0.5, 6, 0, 0, -2, 1, 0.5, 1234567],
        [-1, 1, 3, 1, 1, 1, 0, 1, 0],
        [3, 2.5, 2, 0, -1, 0, 0.5, 0.5, 11],
        [8, 8, 8, -1, -1, -1, 0.5, 0.25, 77],
        [1, 1, 1, -1, -1, -1, 12, 0, 1234567],
        [-1, -1, 0, 1, 1, 2, 1, 2, 1234567],
        [0.5, 0.5, 2, 0.5, 0.25, 1, 0.125, 2, 11],
    ], dtype=np.float32)
    result = wp.zeros((len(cases), 11), dtype=int)
    inputs = [wp.array(cases[:, :3].copy(), dtype=wp.vec3), wp.array(cases[:, 3:6].copy(), dtype=wp.vec3),
              wp.array(cases[:, 6].copy()), wp.array(cases[:, 7].copy()), wp.array(cases[:, 8].astype(np.int32))]
    wp.launch(traverse, dim=len(cases), inputs=[boxes.id, mesh.id, *inputs, result])
    pairs = [
        [(0.5, 0.5, 0), (0.5, 0.5, 2), (1, 0.5, 2)],
        [(4, 4, 0), (4, 4, 2), (5, 4, 0)],
        [(0.25, 0.25, 1), (1, 0.25, 1), (0.25, 1, 1)],
        [(1.5, 1.5, 1), (3, 1.5, 1), (1.5, 3, 1)],
        [(0, 0, 1), (2, 0, 1), (0, -1, 1)],
        [(0, 0, 2), (2, 0, 2), (0, 2, 2)],
        [(0, 0, 1), (0, 0, 2), (0, 1, 2)],
        [(0, 0, 1), (0, 2, 1), (2, 0, 1)],
    ]
    rng = np.random.default_rng(27)
    coords = np.concatenate([np.tile(triangles[0], (len(pairs), 1, 1)), pairs], axis=1)
    coords = np.concatenate([coords, rng.integers(-9, 10, size=(96, 6, 3))]).astype(np.float32)
    contacts = wp.zeros(len(coords), dtype=int)
    wp.launch(intersect, dim=len(coords), inputs=[wp.array(coords, dtype=wp.vec3), contacts])
    reverse = wp.zeros(len(coords), dtype=int)
    swapped = np.concatenate([coords[:, 3:], coords[:, :3]], axis=1)
    wp.launch(intersect, dim=len(coords), inputs=[wp.array(swapped, dtype=wp.vec3), reverse])
    vertices = np.array([(0, 0, 0), (2, 0, 0), (0, 2, 0), (0, 0, 2)], dtype=np.float32)
    ids = np.array([0, 2, 1, 0, 1, 3, 0, 3, 2, 1, 2, 3], dtype=np.int32)
    tetra = wp.Mesh(wp.array(vertices, dtype=wp.vec3), wp.array(ids), support_winding_number=True)
    samples = np.array([
        [0.25, 0.25, 0.25], [0.25, 0.5, -0.125], [0.125, 0.25, 0.5], [1.0, 1.0, 1.0],
        [-0.5, -0.5, 0.5], [0.5, -1, -1], [-0.25, -0.125, -0.5], [2.25, 0.25, 0.125],
        [0.03125, 0.0625, 0.125], [0.6, 0.6, 0.6], [-1, 1, 1], [9, 9, 9],
    ], dtype=np.float32)
    signed = wp.zeros((len(samples), 4), dtype=float)
    wp.launch(classify, dim=len(samples), inputs=[tetra.id, wp.array(samples, dtype=wp.vec3), signed])
    yield [len(triangles), len(cases), len(coords), len(samples)]
    for triangle, group in zip(triangles, group_ids, strict=True):
        yield [*triangle.flatten(), group]
    yield from np.column_stack([cases, result.numpy()])
    yield from np.column_stack([coords.reshape(-1, 18), contacts.numpy(), reverse.numpy()])
    yield from np.column_stack([samples, signed.numpy()])


def write(stream):
    """Preserve the binary32 round-trip digits and both triangle argument orders."""
    for row in generate():
        print(" ".join(format(float(v), ".9g") for v in row), file=stream)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, default=Path(__file__).with_suffix(".txt"))
    parser.add_argument("--check-overloads", action="store_true")
    args = parser.parse_args()
    if wp.__version__ != "1.20.1":
        raise RuntimeError("Expected Warp 1.20.1")
    with wp.ScopedDevice("cpu"), args.output.open("w", encoding="ascii") as stream:
        if args.check_overloads:
            verify = runpy.run_path(str(Path(__file__).with_name("registration-check.py")))["verify"]
            labels = ("aabb", "sphere", "ray", "capsule", "group-", "mesh-box", "mesh-sphere",
                      "triangle-contact", "pseudonormal", "winding", "signed-distance")
            verify(write, stream, labels, 22)
        else:
            write(stream)
