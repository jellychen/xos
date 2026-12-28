"""Generate independent array and ray results with NVIDIA Warp 1.20.1."""

from pathlib import Path

import numpy as np
import warp as wp


@wp.kernel
def multiply(
    left: wp.array2d(dtype=wp.float32),
    right: wp.array2d(dtype=wp.float32),
    output: wp.array2d(dtype=wp.float32),
):
    row, col = wp.tid()
    total = float(0)
    for k in range(left.shape[1]):
        total += left[row, k] * right[k, col]
    output[row, col] = total


@wp.kernel
def trace(mesh: wp.uint64, rays: wp.array2d(dtype=wp.float32), output: wp.array2d(dtype=wp.float32)):
    i = wp.tid()
    origin = wp.vec3(rays[i, 0], rays[i, 1], rays[i, 2])
    direction = wp.vec3(rays[i, 3], rays[i, 4], rays[i, 5])
    hit = wp.mesh_query_ray(mesh, origin, direction, 20.0)
    output[i, 0] = wp.where(hit.result, hit.t, -1.0)
    output[i, 1] = wp.where(wp.mesh_query_ray_anyhit(mesh, origin, direction, 2.5), 1.0, 0.0)
    output[i, 2] = float(wp.mesh_query_ray_count_intersections(mesh, origin, direction))
    output[i, 3] = hit.sign


@wp.kernel
def probe(mesh: wp.uint64, points: wp.array2d(dtype=wp.float32), output: wp.array2d(dtype=wp.float32)):
    i = wp.tid()
    p = wp.vec3(points[i, 0], points[i, 1], points[i, 2])
    hit = wp.mesh_query_point_no_sign(mesh, p, 2.0)
    output[i, 0] = -1.0
    if hit.result:
        position = wp.mesh_eval_position(mesh, hit.face, hit.u, hit.v)
        normal = wp.mesh_eval_face_normal(mesh, hit.face)
        output[i, 0] = float(hit.face)
        output[i, 1] = hit.u
        output[i, 2] = hit.v
        output[i, 3] = wp.length(position - p)
        output[i, 4] = normal[2]
    far = wp.mesh_query_furthest_point_no_sign(mesh, p, 3.0)
    if far.result:
        output[i, 5] = wp.length(wp.mesh_eval_position(mesh, far.face, far.u, far.v) - p)
    mask = int(0)
    for face in wp.mesh_query_sphere(mesh, p, points[i, 3]):
        mask += 1 << face
    output[i, 6] = float(mask)


@wp.kernel
def lookup(cdf: wp.array(dtype=wp.float32), keys: wp.array(dtype=wp.float32), out: wp.array2d(dtype=wp.float32)):
    i = wp.tid()
    state = wp.rand_init(42, i)
    out[i, 0] = float(wp.lower_bound(cdf, keys[i]))
    out[i, 1] = float(wp.lower_bound(cdf, 2, 4, keys[i]))
    out[i, 2] = wp.smoothstep(0.0, 1.0, keys[i])
    out[i, 3] = float(wp.sample_cdf(state, cdf))
    out[i, 4] = float(wp.len(cdf))


@wp.kernel
def sampling(out: wp.array2d(dtype=wp.float32)):
    i = wp.tid()
    state = wp.rand_init(31337, i)
    triangle = wp.sample_triangle(state)
    out[i, 0] = triangle[0]
    out[i, 1] = triangle[1]
    unit_ring = wp.sample_unit_ring(state)
    out[i, 2] = unit_ring[0]
    out[i, 3] = unit_ring[1]
    unit_disk = wp.sample_unit_disk(state)
    out[i, 4] = unit_disk[0]
    out[i, 5] = unit_disk[1]
    unit_square = wp.sample_unit_square(state)
    out[i, 6] = unit_square[0]
    out[i, 7] = unit_square[1]
    unit_hemisphere_surface = wp.sample_unit_hemisphere_surface(state)
    out[i, 8] = unit_hemisphere_surface[0]
    out[i, 9] = unit_hemisphere_surface[1]
    out[i, 10] = unit_hemisphere_surface[2]
    unit_hemisphere = wp.sample_unit_hemisphere(state)
    out[i, 11] = unit_hemisphere[0]
    out[i, 12] = unit_hemisphere[1]
    out[i, 13] = unit_hemisphere[2]
    unit_sphere_surface = wp.sample_unit_sphere_surface(state)
    out[i, 14] = unit_sphere_surface[0]
    out[i, 15] = unit_sphere_surface[1]
    out[i, 16] = unit_sphere_surface[2]
    unit_sphere = wp.sample_unit_sphere(state)
    out[i, 17] = unit_sphere[0]
    out[i, 18] = unit_sphere[1]
    out[i, 19] = unit_sphere[2]
    unit_cube = wp.sample_unit_cube(state)
    out[i, 20] = unit_cube[0]
    out[i, 21] = unit_cube[1]
    out[i, 22] = unit_cube[2]


@wp.kernel
def classify(mesh: wp.uint64, points: wp.array2d(dtype=wp.float32), out: wp.array2d(dtype=wp.float32)):
    i = wp.tid()
    point = wp.vec3(points[i, 0], points[i, 1], points[i, 2])
    closest = wp.mesh_query_point(mesh, point, points[i, 3])
    parity = wp.mesh_query_point_sign_parity(mesh, point, points[i, 3], 3, 0.1)
    if closest.result:
        q = wp.mesh_eval_position(mesh, closest.face, closest.u, closest.v)
        out[i, 0] = closest.sign
        out[i, 1] = closest.sign * wp.length(point - q)
    if parity.result:
        out[i, 2] = parity.sign
    single = wp.mesh_query_point_sign_parity(mesh, point, points[i, 3])
    if single.result:
        out[i, 3] = single.sign


def generate():
    if wp.__version__ != "1.20.1":
        raise RuntimeError("Expected Warp 1.20.1")
    with wp.ScopedDevice("cpu"):
        left = wp.array(np.arange(12, dtype=np.float32).reshape(3, 4)).transpose()
        right = wp.array(np.arange(12, dtype=np.float32).reshape(3, 4))[:, 1:4:2]
        output = wp.zeros((4, 2), dtype=wp.float32)
        wp.launch(multiply, dim=output.shape, inputs=[left, right, output])
        yield from output.numpy()

        vertices = wp.array(
            [(-1, -1, 2), (1, -1, 2), (0, 1, 2), (-2, -2, 4), (2, -2, 4), (0, 2, 4)],
            dtype=wp.vec3,
        )
        mesh = wp.Mesh(vertices, wp.array([0, 1, 2, 3, 4, 5], dtype=wp.int32))
        channels = np.zeros((6, 257), dtype=np.float32)
        for i in range(257):
            channels[:, i] = ((i % 17 - 8) / 6.0, 0.125, -(i % 5) * 0.25, 0, 0, -1 if i % 7 == 0 else 1)
        channels[:, 0] = (0, 0, 2, 0, 0, 1)
        channels[:, 1] = (0, 0, 3, 0, 0, -1)
        rays = wp.array(channels).transpose()
        distance = wp.zeros((257, 4), dtype=wp.float32)
        wp.launch(trace, dim=257, inputs=[mesh.id, rays, distance])
        yield from distance.numpy()

        vertices = wp.array(
            [(0, 0, 0), (2, 0, 0), (0, 2, 0), (0, 0, 3), (0, 2, 3), (2, 0, 3),
             (4, 0, 0), (5, 0, 0), (6, 0, 0)],
            dtype=wp.vec3,
        )
        mesh = wp.Mesh(vertices, wp.array(list(range(9)), dtype=wp.int32))
        probes = np.array([
            [0.25, 0.5, 1, 1], [1, 1, 3, -1], [2, 2, 0, 0.5], [0, 0, -2, 2],
            [-1, -1, 3, 2], [4.5, 0, 0, 0], [5, 1, 0, 1], [0, 0, 1.25, 2],
            [1, 0.25, 2, 1], [0.5, -0.25, 0, 0.25], [10, 20, 30, 1], [0.75, 0.25, 0, 0],
        ], dtype=np.float32)
        yield from probes
        results = wp.zeros((len(probes), 7), dtype=wp.float32)
        wp.launch(probe, dim=len(probes), inputs=[mesh.id, wp.array(probes), results])
        yield from results.numpy()

        cdf = wp.array([0.125, 0.5, 0.5, 0.75, 1.0], dtype=wp.float32)
        keys = wp.array([-1, 0, 0.125, 0.25, 0.5, 0.6, 0.9, 1, 2], dtype=wp.float32)
        samples = wp.zeros((9, 5), dtype=wp.float32)
        wp.launch(lookup, dim=9, inputs=[cdf, keys, samples])
        yield from samples.numpy()

        points = wp.zeros((32, 23), dtype=wp.float32)
        wp.launch(sampling, dim=32, inputs=[points])
        yield from points.numpy()

        corners = wp.array(
            [(0, 0, 0), (1, 0, 0), (1, 1, 0), (0, 1, 0),
             (0, 0, 1), (1, 0, 1), (1, 1, 1), (0, 1, 1)], dtype=wp.vec3,
        )
        indices = wp.array(
            [0, 3, 2, 0, 2, 1, 4, 5, 6, 4, 6, 7, 0, 1, 5, 0, 5, 4,
             2, 3, 7, 2, 7, 6, 0, 4, 7, 0, 7, 3, 1, 2, 6, 1, 6, 5], dtype=wp.int32,
        )
        cube = wp.Mesh(corners, indices)
        positions = np.array([
            [0.1, 0.25, 0.7, 2], [0.85, 0.62, 0.32, 2], [0.6, 0.9, 0.32, 2],
            [1.75, 0.22, 0.37, 2], [-0.2, 0.28, 0.53, 2], [-0.75, -0.4, 0.23, 2],
            [0.25, 0.37, 1.5, 0.5], [0.2, 0.57, 0.37, 0.05],
        ], dtype=np.float32)
        yield from positions
        signs = wp.zeros((len(positions), 4), dtype=wp.float32)
        wp.launch(classify, dim=len(positions), inputs=[cube.id, wp.array(positions), signs])
        yield from signs.numpy()


if __name__ == "__main__":
    rows = [" ".join(format(float(value), ".9g") for value in row) for row in generate()]
    Path(__file__).with_suffix(".txt").write_text("\n".join(rows) + "\n", encoding="ascii")
