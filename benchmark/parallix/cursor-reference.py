"""Trace typed and runtime-selected spatial iterators with Warp 1.20.1 CPU."""

import argparse
import csv
from pathlib import Path
import sys

import numpy as np
import warp as wp
from warp._src import types
from warp._src.codegen import Adjoint
from warp._src.context import builtin_functions

CASES = (("boxes", "bvh_query_next", 4), ("mesh", "mesh_query_next", 2),
         ("compat", "mesh_query_aabb_next", 2), ("box_mesh", "mesh_query_next", 0),
         ("sphere_mesh", "mesh_query_aabb_next", 1))


def program(kind):
    """Exercise nested query merges and both mesh iterator spellings."""
    @wp.kernel(module="unique", enable_backward=False)
    def run(handle: wp.uint64, samples: wp.array2d[float], output: wp.array2d[int]):
        i = wp.tid()
        p = wp.vec3(samples[i, 0], samples[i, 1], samples[i, 2])
        d = wp.vec3(samples[i, 3], samples[i, 4], samples[i, 5])
        radius = samples[i, 6]
        limit = samples[i, 7]
        h = wp.vec3(radius)
        if wp.static(kind == 0):
            if i % 4 == 0:
                q = wp.bvh_query_aabb(handle, p - h, p + h)
            elif i % 4 == 1:
                q = wp.bvh_query_sphere(handle, p, radius)
            elif i % 4 == 2:
                q = wp.bvh_query_ray(handle, p, d)
            else:
                q = wp.bvh_query_capsule(handle, p, d, radius)
        elif wp.static(kind == 3):
            q = wp.mesh_query_aabb(handle, p - h, p + h)
        elif wp.static(kind == 4):
            q = wp.mesh_query_sphere(handle, p, radius)
        else:
            if i % 2 == 0:
                q = wp.mesh_query_aabb(handle, p - h, p + h)
            else:
                q = wp.mesh_query_sphere(handle, p, radius)
        j = int(29)
        last = int(29)
        mask = int(0)
        count = int(0)
        errors = int(0)
        ended = int(0)
        # Two failed advances must leave the index untouched, including on empty walks.
        while ended < 2 and count < 20:
            if wp.static(kind == 0):
                hit = wp.bvh_query_next(q, j, limit)
            elif wp.static(kind == 1 or kind == 3):
                hit = wp.mesh_query_next(q, j)
            else:
                hit = wp.mesh_query_aabb_next(q, j)
            if hit:
                errors += ended
                count += 1
                mask += 1 << j
                last = j
            else:
                errors += int(j != last)
                ended += 1
        output[i, 0] = mask
        output[i, 1] = count
        output[i, 2] = errors

    return run


def geometry():
    """Combine flat, skew, segment and point primitives in the same hierarchy."""
    flat = [[[0, 0, z], [2, 0, z], [0, 2, z]] for z in range(4)]
    edges = [[[0, 0, 6], [1, 1, 6], [7, 7, 6]], [[-2, 0, 8]] * 3,
             [[2, 1, -2], [1, 1, -2], [4, 1, -2]], [[4, 0, -3], [0, 0, -3], [3, 0, -3]]]
    other = np.random.default_rng(135966).uniform(-3, 4, (11, 3, 3))
    other[:, :, 0] += 6
    return np.concatenate([flat, edges, other]).astype("<f4")


def inputs(lanes, seed, faces):
    """Include zero radii, exact cutoffs, negative directions and degenerate contacts."""
    rng = np.random.default_rng(seed)
    values = rng.uniform(-1, 1, (lanes, 8)).astype("<f4")
    values[:, :3] += faces[rng.integers(0, len(faces), size=lanes), 0]
    values[:, 6] = rng.uniform(0, 2, lanes)
    values[:, 7] = rng.uniform(0, 12, lanes)
    values[::13, 6] = 0
    values[1::13, 6] = 32
    values[2::13, 7] = 0
    values[3::13, 3:6] = [0, 0, -1]
    values[:4] = [1.25, 1.25, 0, 0, 0, 1, 0, 2]
    values[4:8] = [0.25, 0.25, 2, 0, 0, -1, 0.5, 1]
    values[8:12] = [-2, 0, 8, 1, 0, 0, 0, 0]
    values[12:16] = [0.5, 0.5, 0, 0, 0, 1, 0, 2]
    values[16:48, :2] = np.linspace(0.01, 0.99, 32)[:, None]
    values[16:48, 2] = 6
    values[16:48, 6] = 0
    values[48:52] = [2.5, 1, -2, 1, 0, 0, 0, 1]
    values[52:56] = [3.125, 0, -3, -1, 0, 0, 0, 0.5]
    return values


def generate(args, stream, manifest):
    """Pin actual compiler choices, input words and complete per-lane result triples."""
    faces = geometry()
    # Reverse the initial order and move every primitive away from its final
    # location. Both traversals must use the updated positions and bounds.
    initial = (faces[::-1] + np.float32(64)) if args.refit else faces
    points = wp.array(initial.reshape(-1, 3), dtype=wp.vec3)
    lowers = wp.array(initial.min(axis=1), dtype=wp.vec3)
    uppers = wp.array(initial.max(axis=1), dtype=wp.vec3)
    mesh = wp.Mesh(points, wp.array(np.arange(faces.size // 3, dtype="i")))
    boxes = wp.Bvh(lowers, uppers)
    if args.refit:
        points.assign(wp.array(faces.reshape(-1, 3), dtype=wp.vec3))
        lowers.assign(wp.array(faces.min(axis=1), dtype=wp.vec3))
        uppers.assign(wp.array(faces.max(axis=1), dtype=wp.vec3))
        mesh.refit()
        boxes.refit()
        print("Refitted Warp mesh and BVH", flush=True)
    samples = inputs(args.lanes, args.seed, faces)
    data = wp.array(samples)
    print(args.lanes, args.seed, len(faces), file=stream)
    for values in (faces, samples):
        values.view("u4").tofile(stream, sep=" ", format="%u")
        stream.write("\n")
    writer = csv.writer(manifest)
    writer.writerow(["program", "symbol", "ordinal", "signature", "inputs"])
    selected = set()

    def capture(frame, event, fn):
        if event == "return" and frame.f_code is Adjoint.resolve_func.__code__ and fn and fn.key.endswith("_next"):
            selected.add((fn.key, builtin_functions[fn.key].overloads.index(fn)))

    results = []
    for kind, (name, symbol, ordinal) in enumerate(CASES):
        selected.clear()
        out = wp.zeros((args.lanes, 3), dtype=wp.int32)
        kernel = program(kind)
        previous = sys.getprofile()
        try:
            sys.setprofile(capture)
            wp.launch(kernel, dim=args.lanes, inputs=[boxes.id if kind == 0 else mesh.id, data, out])
        finally:
            sys.setprofile(previous)
        if selected != {(symbol, ordinal)}:
            raise ValueError(f"Unverified dispatch for {name}: {selected}")
        fn = builtin_functions[symbol].overloads[ordinal]
        types_used = ", ".join(f"{k}={types.type_repr(v)}" for k, v in fn.input_types.items())
        writer.writerow([name, "warp." + symbol, ordinal, str(fn.signature), types_used])
        result = out.numpy().copy()
        if result[:, 2].any() or any(int(m).bit_count() != n for m, n in result[:, :2]):
            raise ValueError(f"Invalid Warp iterator contract for {name}")
        results.append(result)
        print(name, file=stream)
        result.tofile(stream, sep=" ", format="%u")
        stream.write("\n")
        print("Confirmed", name, symbol, ordinal, "hits", result[:, 1].sum(), flush=True)
    if (not np.array_equal(results[1], results[2])
            or not np.array_equal(results[1][::2], results[3][::2])
            or not np.array_equal(results[1][1::2], results[4][1::2])
            or not np.array_equal(results[0][:4, 0], [1, 1, 3, 7])
            or not np.array_equal(results[1][:4, 0], [1, 0, 1, 0])):
        raise ValueError("Inconsistent static, dynamic or endpoint results")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--manifest", type=Path, required=True)
    parser.add_argument("--lanes", type=int, default=257)
    parser.add_argument("--seed", type=int, default=1228705)
    parser.add_argument("--refit", action="store_true", help="Refit both trees before querying")
    args = parser.parse_args()
    if (wp.__version__ != "1.20.1" or sys.byteorder != "little" or not 0 <= args.seed < 2**32
            or not 64 <= args.lanes <= 1_000_000):
        parser.error("Use little-endian Warp 1.20.1, 64..1000000 queries and a uint32 seed")
    wp.config.cache_kernels = False
    with wp.ScopedDevice("cpu"), args.output.open("x", encoding="ascii") as stream, \
            args.manifest.open("x", encoding="ascii", newline="") as manifest:
        generate(args, stream, manifest)
