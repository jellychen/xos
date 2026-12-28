"""Compare both Warp point-query interfaces and their seeded derivatives on closed meshes."""

import argparse
import csv
from pathlib import Path
import sys

import numpy as np
import warp as wp
from warp._src import types
from warp._src.codegen import Adjoint
from warp._src.context import builtin_functions

QUERIES = ("point_no_sign", "furthest_point_no_sign", "point", "point_sign_normal",
           "point_sign_parity", "point_sign_winding_number")


def program(kind, legacy):
    """Keep output arguments live across misses and seed successful barycentrics only."""
    @wp.kernel(module="unique")
    def run(mesh: wp.uint64, points: wp.array[wp.vec3], bounds: wp.array[float],
            coords: wp.array[wp.vec3], info: wp.array2d[float]):
        lane = wp.tid()
        p = points[lane]
        limit = bounds[lane]
        if wp.static(legacy):
            face = int(2)
            u = float(4.0)
            v = float(5.0)
            sign = float(0.0)
            if wp.static(kind == 0):
                hit = wp.mesh_query_point_no_sign(mesh, p, limit, face, u, v)
            elif wp.static(kind == 1):
                hit = wp.mesh_query_furthest_point_no_sign(mesh, p, limit, face, u, v)
            else:
                sign = float(3.0)
                if wp.static(kind == 2):
                    hit = wp.mesh_query_point(mesh, p, limit, sign, face, u, v)
                elif wp.static(kind == 3):
                    hit = wp.mesh_query_point_sign_normal(mesh, p, limit, sign, face, u, v, 0.001)
                elif wp.static(kind == 4):
                    hit = wp.mesh_query_point_sign_parity(mesh, p, limit, sign, face, u, v, 3, 0.125)
                else:
                    hit = wp.mesh_query_point_sign_winding_number(mesh, p, limit, sign, face, u, v, 2.0, 0.5)
            if hit:
                coords[lane] = wp.vec3(u, v, sign)
            else:
                info[lane, 3] = u - 4.0
                info[lane, 4] = v - 5.0
                face = face - 2
                if wp.static(kind >= 2):
                    sign = sign - 3.0
        else:
            if wp.static(kind == 0):
                q = wp.mesh_query_point_no_sign(mesh, p, limit)
            elif wp.static(kind == 1):
                q = wp.mesh_query_furthest_point_no_sign(mesh, p, limit)
            elif wp.static(kind == 2):
                q = wp.mesh_query_point(mesh, p, limit)
            elif wp.static(kind == 3):
                q = wp.mesh_query_point_sign_normal(mesh, p, limit, 0.001)
            elif wp.static(kind == 4):
                q = wp.mesh_query_point_sign_parity(mesh, p, limit, 3, 0.125)
            else:
                q = wp.mesh_query_point_sign_winding_number(mesh, p, limit, 2.0, 0.5)
            hit = q.result
            face = q.face
            sign = q.sign
            if hit:
                coords[lane] = wp.vec3(q.u, q.v, q.sign)
            else:
                info[lane, 3] = q.u
                info[lane, 4] = q.v
        info[lane, 0] = float(hit)
        info[lane, 1] = float(face)
        info[lane, 2] = sign

    return run


def generate(args, stream, manifest):
    """Compare both overloads with nonuniform weights, strict bounds and geometric ties."""
    rng = np.random.default_rng(args.seed)
    lanes = args.lanes
    vertices = np.array([[0, 0, 0], [2, 0, 0], [0, 2, 0], [0, 0, 2]], "f")
    if lanes != 131:
        # Exercise every coordinate of the reverse projection on a skew tetrahedron.
        vertices = np.array([[0.31, -0.45, -0.2], [2.62, 0.75, 0.125],
                             [-0.375, 1.83, 0.625], [0.25, 0.64, 2.375]], "f")
    corners = np.array([1, 2, 3, 0, 2, 1, 0, 1, 3, 0, 3, 2], "i")
    mesh = wp.Mesh(wp.array(vertices, dtype=wp.vec3), wp.array(corners), support_winding_number=True,
                   bvh_constructor="sah")
    points = rng.uniform(-2.5, 3.5, (lanes, 3)).astype("f")
    points[::4] = rng.uniform(0.01, 0.65, points[::4].shape)
    points[:16] = [[0, 0, 0], [2, 0, 0], [0, 2, 0], [0, 0, 2], [1, 0, 0], [0, 1, 1],
                   [0.25, 0.5, 0], [1, 1, 1], [0.5, 0.5, 0.5], [-1, -1, -1], [0.25, -1, 1],
                   [0.25, 1, -1], [2, 2, 2], [1, -2, 0], [0.2, 0.3, 0.4], [1, 1, 0]]
    bounds = np.full(lanes, 8, "f")
    bounds[16::7] = rng.uniform(0, 3, len(bounds[16::7]))
    bounds[18::19] = 0
    bounds[10] = 1
    seeds = rng.uniform(-5, 5, (lanes, 2)).astype("f")
    seeds[:2] = np.eye(2, dtype="f")
    selected = set()

    def capture(frame, event, fn):
        if event == "return" and frame.f_code is Adjoint.resolve_func.__code__ and fn and fn.key.startswith("mesh_query_"):
            selected.add((fn.key, builtin_functions[fn.key].overloads.index(fn)))

    def words(values):
        np.ascontiguousarray(values).view("u4").tofile(stream, sep=" ", format="%u")
        stream.write("\n")

    print(lanes, args.seed, file=stream)
    words(vertices[corners])
    words(np.column_stack([points, bounds, seeds]))
    writer = csv.writer(manifest)
    writer.writerow(["program", "symbol", "ordinal", "signature", "inputs"])
    for kind, name in enumerate(QUERIES):
        for legacy in (False, True):
            key = name + ("_out" if legacy else "_value")
            selected.clear()
            p = wp.array(points, dtype=wp.vec3, requires_grad=True)
            limit = wp.array((8 - bounds) if kind == 1 else bounds, requires_grad=True)
            coords = wp.zeros(lanes, dtype=wp.vec3, requires_grad=True)
            info = wp.zeros((lanes, 5), dtype=wp.float32)
            kernel = program(kind, legacy)
            previous = sys.getprofile()
            try:
                sys.setprofile(capture)
                with wp.Tape() as tape:
                    wp.launch(kernel, dim=lanes, inputs=[mesh.id, p, limit], outputs=[coords, info])
            finally:
                sys.setprofile(previous)
            weights = np.column_stack([seeds, np.ones(lanes, "f")])
            tape.backward(grads={coords: wp.array(weights, dtype=wp.vec3)})
            symbol = "mesh_query_" + name
            ordinal = int(not legacy)
            if selected != {(symbol, ordinal)}:
                raise ValueError(f"Changed point query dispatch {key} {selected}")
            fn = builtin_functions[symbol].overloads[ordinal]
            types_used = ", ".join(f"{k}={types.type_repr(v)}" for k, v in fn.input_types.items())
            writer.writerow([key, "warp." + symbol, ordinal, str(fn.signature), types_used])
            data = info.numpy()
            result = np.column_stack([data[:, :3], coords.numpy()[:, :2], p.grad.numpy(), limit.grad.numpy()])
            if not np.array_equal(coords.numpy()[:, 2], data[:, 2]):
                raise ValueError(f"Different signed classification {key}")
            active = np.count_nonzero(result[:, 5:8])
            if (not np.isfinite(result).all() or not active or not 0 < data[:, 0].sum() < lanes
                    or np.any(data[:, 3:].view("u4")) or np.any(result[data[:, 0] == 0].view("u4"))):
                raise ValueError(f"Invalid output {key} {active}")
            if legacy and not np.array_equal(result.view("u4"), reference.view("u4")):
                raise ValueError(f"Different point overloads {key}")
            reference = result.copy()
            print(key, file=stream)
            words(result)
            print("Confirmed", key, int(data[:, 0].sum()), "hits", active, "gradient words", flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--manifest", type=Path, required=True)
    parser.add_argument("--lanes", type=int, default=131)
    parser.add_argument("--seed", type=int, default=670141)
    args = parser.parse_args()
    if (wp.__version__ != "1.20.1" or sys.byteorder != "little" or not 0 <= args.seed < 2**32
            or not 64 <= args.lanes <= 131072):
        parser.error("Use little-endian Warp 1.20.1, 64..131072 queries and a uint32 seed")
    wp.config.cache_kernels = False
    with wp.ScopedDevice("cpu"), args.output.open("x", encoding="ascii") as stream, \
            args.manifest.open("x", encoding="ascii", newline="") as manifest:
        generate(args, stream, manifest)
