"""Generate indexed ray hits and per-input Tape gradients with Warp 1.20.1 CPU."""

import argparse
import hashlib
from pathlib import Path
import struct
import sys

import numpy as np
import warp as wp
from warp._src.codegen import Adjoint
from warp._src.context import builtin_functions


def ray_kernel(legacy):
    """Run both documented signatures independently and seed only successful hits."""
    @wp.kernel(module="unique")
    def trace(mesh: wp.uint64, origins: wp.array[wp.vec3], directions: wp.array[wp.vec3],
              bounds: wp.array[float], tuv: wp.array[wp.vec3], info: wp.array2d[float]):
        lane = wp.tid()
        p = origins[lane]
        d = directions[lane]
        limit = bounds[lane]
        if wp.static(legacy):
            # The legacy API leaves all caller-owned output parameters untouched on a miss.
            t = float(1.0)
            u = float(2.0)
            v = float(3.0)
            sign = float(4.0)
            normal = wp.vec3(5.0, 6.0, 7.0)
            face = int(7)
            hit = wp.mesh_query_ray(mesh, p, d, limit, t, u, v, sign, normal, face)
            if hit:
                tuv[lane] = wp.vec3(t, u, v)
            else:
                # Keep the miss residual separate from the seeded hit path.
                info[lane, 6] = t - 1.0
                info[lane, 7] = u - 2.0
                info[lane, 8] = v - 3.0
                face = face - 7
                sign = sign - 4.0
                normal = normal - wp.vec3(5.0, 6.0, 7.0)
        else:
            query = wp.mesh_query_ray(mesh, p, d, limit)
            hit = query.result
            face = query.face
            sign = query.sign
            normal = query.normal
            if hit:
                tuv[lane] = wp.vec3(query.t, query.u, query.v)
        info[lane, 0] = float(hit)
        info[lane, 1] = float(face)
        info[lane, 2] = sign
        for j in range(3):
            info[lane, j + 3] = normal[j]

    return trace


@wp.kernel(module="unique")
def evaluate(mesh: wp.uint64, coords: wp.array[wp.vec2], position: wp.array[wp.vec3],
             velocity: wp.array[wp.vec3], info: wp.array2d[float]):
    lane = wp.tid()
    corner = lane % 48
    face = corner // 3
    uv = coords[lane]
    position[lane] = wp.mesh_eval_position(mesh, face, uv[0], uv[1])
    velocity[lane] = wp.mesh_eval_velocity(mesh, face, uv[0], uv[1])
    normal = wp.mesh_eval_face_normal(mesh, face)
    index = wp.mesh_get_index(mesh, corner)
    point = wp.mesh_get_point(mesh, corner)
    speed = wp.mesh_get_velocity(mesh, corner)
    desc = wp.mesh_get(mesh)
    info[lane, 0] = float(index)
    for j in range(3):
        info[lane, 1 + j] = normal[j]
        info[lane, 4 + j] = point[j]
        info[lane, 7 + j] = speed[j]
        info[lane, 10 + j] = desc.points[lane % 32][j]


def capture(frame, event, fn):
    """Collect the actual compiler selection, never inferring it from names alone."""
    if event == "return" and frame.f_code is Adjoint.resolve_func.__code__ and fn and fn.key.startswith("mesh_"):
        selected.add((fn.key, builtin_functions[fn.key].overloads.index(fn)))


selected = set()


def geometry():
    """Rotate each tile's axes and wind two adjacent triangles around a shared edge."""
    vertices, faces = [], []
    for tile in range(8):
        base = len(vertices)
        local = np.array([[-2., -2., 0.], [2., -2., 0.25], [-2., 2., -0.5], [2., 2., 1.0]], "f")
        if tile == 0:
            local[:, 2] = 0
        local = np.roll(local, tile % 3, axis=1)
        local[:, 0] += 16 * tile
        vertices.extend(local)
        faces.extend([base, base + 1, base + 2, base + 3, base + 2, base + 1])
    return np.array(vertices, "f"), np.array(faces, "i")


def generate(path, lanes, seed, words, edge_cases):
    """Mix interior, exterior, parallel, grazing, clipped and shared-boundary rays."""
    rng = np.random.default_rng(seed)
    points, corners = geometry()
    speeds = rng.uniform(-5., 5., points.shape).astype("f")
    triangles = points[corners].reshape(-1, 3, 3)[np.arange(lanes) % 16]
    coords = rng.uniform(-0.25, 1.125, (lanes, 2)).astype("f")
    weights = np.column_stack([coords, 1. - coords.sum(axis=1)])
    targets = (triangles * weights[:, :, None]).sum(axis=1)
    directions = rng.uniform(-2., 2., targets.shape).astype("f")
    origins = targets - directions * rng.uniform(0.125, 2., (lanes, 1)).astype("f")
    if edge_cases:
        # Land directly on shared edges and one representable step to each side.
        # Dyadic coordinates keep the intended edge points exact before perturbation.
        group = np.arange(lanes) // 3
        face = points[corners].reshape(-1, 3, 3)[(group % 8) * 2]
        fraction = rng.integers(0, 1025, (len(group[::3]), 1)).astype("f")[group] / 1024.
        target = face[:, 1] * fraction + face[:, 2] * (1. - fraction)
        directions = np.zeros_like(target)
        axis = (group % 8 + 2) % 3
        side = np.where(group % 16 < 8, 1., -1.).astype("f")
        directions[np.arange(lanes), axis] = side
        origins = target - directions * 2.
        coordinate = (np.arange(lanes), (axis + 1) % 3)
        x = origins[coordinate]
        step = np.arange(lanes) % 3
        origins[coordinate] = np.where(step == 1, np.nextafter(x, np.float32(np.inf)),
                                       np.where(step == 2, np.nextafter(x, np.float32(-np.inf)), x))
    bounds = np.full(lanes, 3., "f")
    bounds[::17] = 0.0625
    edges = [
        ((0, 0, 2), (0, 0, -1), 4), ((0, 0, -2), (0, 0, 1), 4),
        ((-2, -2, 2), (0, 0, -1), 4), ((2, 2, 2), (0, 0, -1), 4),
        ((0, 0, 0), (0, 0, -1), 4), ((0, 0, 2), (0, 0, -1), 2),
        ((1, 1, 1), (0, 0, 1), 4), ((1, 1, 1), (1, 0, 0), 4),
        ((0, 0, 1), (1, 1, -1), 4), ((0, 0, 1), (-1, -1, -1), 4),
        ((1, 0, 1), (-1, 0, -1), 4), ((-1, 0, -1), (1, 0, 1), 4),
    ]
    for i, (p, d, limit) in enumerate(edges):
        origins[i], directions[i], bounds[i] = p, d, limit
    weights = rng.uniform(-3., 3., (lanes, 3)).astype("f")
    weights[:3] = np.eye(3, dtype="f")
    mesh = wp.Mesh(wp.array(points, dtype=wp.vec3), wp.array(corners, dtype=wp.int32),
                   velocities=wp.array(speeds, dtype=wp.vec3), bvh_constructor="sah")
    seed_vec = wp.array(weights, dtype=wp.vec3)
    arrays = []
    for legacy in (False, True):
        p, d = [wp.array(arg, dtype=wp.vec3, requires_grad=True) for arg in (origins, directions)]
        limit = wp.array(bounds, requires_grad=True)
        tuv = wp.zeros_like(p, requires_grad=True)
        info = wp.zeros((lanes, 9), dtype=wp.float32)
        with wp.Tape() as tape:
            wp.launch(ray_kernel(legacy), dim=lanes, inputs=[mesh.id, p, d, limit], outputs=[tuv, info])
        tape.backward(grads={tuv: seed_vec})
        if np.any(info.numpy()[:, 6:].view("u4")):
            raise ValueError("Legacy ray outputs overwritten on a miss")
        result = np.column_stack([info.numpy()[:, :6], tuv.numpy(), p.grad.numpy(), d.grad.numpy(), limit.grad.numpy()])
        if not np.isfinite(result).all() or not np.any(result[:, 9:15]):
            raise ValueError("Invalid ray derivative")
        print("Ray", legacy, "hits", int(result[:, 0].sum()), "active", np.count_nonzero(result[:, 9:15]))
        if legacy:
            if not np.array_equal(arrays[0].view("u4"), result.view("u4")):
                print("Overload mismatches", np.count_nonzero(arrays[0].view("u4") != result.view("u4"), axis=0))
                raise ValueError("The two ray overloads disagree")
        else:
            arrays.append(result)
    uv = wp.array(coords, dtype=wp.vec2, requires_grad=True)
    pos = wp.zeros(lanes, dtype=wp.vec3, requires_grad=True)
    vel = wp.zeros_like(pos, requires_grad=True)
    attrs = wp.zeros((lanes, 13), dtype=wp.float32)
    with wp.Tape() as tape:
        wp.launch(evaluate, dim=lanes, inputs=[mesh.id, uv], outputs=[pos, vel, attrs])
    arrays.extend([attrs.numpy(), pos.numpy(), vel.numpy()])
    for output in (pos, vel):
        tape.zero()
        tape.backward(grads={output: seed_vec})
        arrays.append(uv.grad.numpy().copy())
    inputs = np.column_stack([origins, directions, bounds, weights, coords])
    expected = np.column_stack(arrays)
    if inputs.shape != (lanes, 12) or expected.shape != (lanes, 39):
        raise ValueError("Unexpected layout")
    if words:
        np.savetxt(words, expected.view("u4"), fmt="%u")
    with path.open("wb") as stream:
        stream.write(struct.pack("<8sII", b"WP1201R1", seed, lanes))
        for block in (points, speeds, corners, inputs, expected):
            block.tofile(stream)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("path", type=Path)
    parser.add_argument("--words", type=Path, help="Write raw reference result columns for auditing")
    parser.add_argument("--lanes", type=int, default=4097)
    parser.add_argument("--edges", action="store_true", help="Target shared edges and adjacent float32 origins")
    parser.add_argument("--seed", type=int, default=347921)
    args = parser.parse_args()
    if not 0 <= args.seed < 2**32:
        parser.error("Use a uint32 seed")
    if args.words and args.words.resolve() == args.path.resolve():
        parser.error("Use distinct paths for the binary fixture and result columns")
    if wp.__version__ != "1.20.1" or not 48 <= args.lanes <= 1000000 or sys.byteorder != "little":
        parser.error("Use Warp 1.20.1 on a little-endian host with 48 to 1000000 lanes")
    wp.config.cache_kernels = False
    with wp.ScopedDevice("cpu"):
        previous = sys.getprofile()
        try:
            sys.setprofile(capture)
            generate(args.path, args.lanes, args.seed, args.words, args.edges)
        finally:
            sys.setprofile(previous)
    required = {("mesh_" + name, 0) for name in ("query_ray", "get_index", "get_point", "get_velocity",
                "get", "eval_position", "eval_velocity", "eval_face_normal")} | {("mesh_query_ray", 1)}
    if selected != required:
        raise ValueError(f"Unexpected compiler selection {selected}")
    print("Confirmed", sorted(selected))
    with args.path.open("rb") as source:
        digest = hashlib.file_digest(source, "sha256").hexdigest()
    pinned = {(4097, 347921, False): "cb48d4855c68fb409502d76926418680a899988376e57b52dc3ffa826361b144",
              (1000000, 347921, False): "579967d806486b293c87d88d659d726fe340182f8c99885177ce92d0c0d7da8f",
              (65536, 0, True): "ae793427741697c323a0a15a05ae3bd2ff58cb306de753d6db7676b844c09639"}
    if pinned.get((args.lanes, args.seed, args.edges), digest) != digest:
        raise ValueError(f"Different Warp ray fixture {digest}")
    print(f"PARALLIX_FIXTURE,{args.path.stat().st_size},{digest}", flush=True)
