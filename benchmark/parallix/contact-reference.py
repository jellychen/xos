"""Trace closest segment pairs, endpoint adjoints and triangle intersections with Warp 1.20.1 CPU."""

import argparse
import csv
from pathlib import Path
import sys

import numpy as np
import warp as wp
from warp._src import types
from warp._src.codegen import Adjoint
from warp._src.context import builtin_functions

CASES = (("edges", "closest_point_edge_edge", 0), ("triangles32", "intersect_tri_tri", 0),
         ("triangles64", "intersect_tri_tri", 1))


@wp.kernel(module="unique")
def closest(p: wp.array[wp.vec3], q: wp.array[wp.vec3], a: wp.array[wp.vec3],
            b: wp.array[wp.vec3], threshold: wp.array[float], result: wp.array[wp.vec3]):
    i = wp.tid()
    result[i] = wp.closest_point_edge_edge(p[i], q[i], a[i], b[i], threshold[i])


def intersections(vector):
    """Compile each precision separately so tracing distinguishes the overloads."""
    @wp.kernel(module="unique", enable_backward=False)
    def overlap(vertices: wp.array2d[vector], result: wp.array[int]):
        i = wp.tid()
        result[i] = wp.intersect_tri_tri(vertices[i, 0], vertices[i, 1], vertices[i, 2],
                                         vertices[i, 3], vertices[i, 4], vertices[i, 5])
    return overlap


def edges(rng, lanes):
    """Sample all point, clamped endpoint, interior and near-parallel branches."""
    samples = rng.uniform(-3, 3, (lanes, 16)).astype("<f4")
    samples[:, 12] = 1.e-6
    samples[::7, 3:6] = samples[::7, :3]
    samples[::11, 9:12] = samples[::11, 6:9]
    samples[::17, 6:9] = samples[::17, :3]
    samples[::23, 9:12] = samples[::23, 3:6]
    samples[::31, 12] = 0
    # Fix the first edge on the X axis and pass the second through the same
    # interior point in projection, straddling the gradient damping threshold.
    near = samples[::5]
    slope = np.exp2(rng.uniform(-14, -6, len(near))).astype("f")
    near[:, :12] = [0, 0, 0, 1, 0, 0, -0.125, 0, 0.25, 0.875, 0, 0.25]
    near[:, 7] = -slope * .5
    near[:, 10] = slope * .5
    samples[:16, :12] = [0, 0, 0, 1, 0, 0, .5, -1, 1, .5, 1, 1]
    samples[0, :12] = 0
    samples[1, 3] = 0
    samples[2, 10] = -1
    samples[3, [3, 10]] = [0, -1]
    samples[4:6, [6, 9]] = [[0, 0], [1, 1]]
    samples[6, [8, 11]] = 0
    samples[7, 7] = 0
    samples[8, 10] = 0
    samples[9, 7] = .25
    samples[10, 10] = -.25
    samples[11, 12] = 1
    samples[12, 12] = 4
    samples[13, 6:12] = [0, 1, 0, 1, 1, 0]
    samples[14, 6:12] = [1, 1, 0, 0, 1, 0]
    samples[15, 6:12] = samples[15, :6]
    return samples


def triangles(rng, lanes):
    """Swap triangle order, include flat faces and discriminate FP32 from FP64."""
    faces = rng.uniform(-2, 2, (lanes, 6, 3))
    faces[::3, :, 2] = 0
    faces[::7, 3] = faces[::7, 0]
    faces[::13, 5] = faces[::13, 4]
    faces[::19, 1] = faces[::19, 0]
    faces[::29, 3:6] = faces[::29, :3]
    faces[::37, :, 0] += 2**27
    faces[:12] = [[0, 0, 0], [1, 0, 0], [0, 1, 0],
                  [.125, .125, 0], [.25, .125, 0], [.125, .25, 0]]
    faces[:5, 3:, 2] = np.array([0, np.nextafter(1e-6, 0), 1e-6, np.nextafter(1e-6, 1), 2e-6])[:, None]
    faces[5:8, 3:, 0] += np.array([.75, .75+2**-40, .75-2**-40])[:, None]
    faces[8, 3:] = faces[8, :3]
    faces[9, 3:] = [0, 0, 0]
    faces[10, 3:] = [.1, .1, 0]
    faces[11, :, 0] += 2**30
    faces[12:24] = faces[:12, [3, 4, 5, 0, 1, 2]]
    return faces


def generate(args, stream, manifest):
    """Store exact raw input/output words and verify Warp compiler dispatch."""
    lanes = args.lanes
    rng = np.random.default_rng(args.seed)
    samples = edges(rng, lanes)
    faces = triangles(rng, lanes)
    print(lanes, args.seed, file=stream)
    writer = csv.writer(manifest)
    writer.writerow(["program", "symbol", "ordinal", "signature", "inputs"])
    selected = set()

    def capture(frame, event, fn):
        if (event == "return" and frame.f_code is Adjoint.resolve_func.__code__ and fn
                and fn.key in ("closest_point_edge_edge", "intersect_tri_tri")):
            selected.add((fn.key, builtin_functions[fn.key].overloads.index(fn)))

    def words(data):
        np.ascontiguousarray(data).view("u4").tofile(stream, sep=" ", format="%u")
        stream.write("\n")

    for kind, (name, symbol, ordinal) in enumerate(CASES):
        selected.clear()
        print(name, file=stream)
        if not kind:
            words(samples)
            inputs = [wp.array(samples[:, i:i+3].copy(), dtype=wp.vec3, requires_grad=True)
                      for i in (0, 3, 6, 9)]
            inputs.append(wp.array(samples[:, 12].copy(), requires_grad=True))
            out = wp.zeros(lanes, dtype=wp.vec3, requires_grad=True)
            kernel = closest
        else:
            vector = wp.vec3f if kind == 1 else wp.vec3d
            points = faces.astype("<f4" if kind == 1 else "<f8")
            words(points)
            inputs = [wp.array(points, dtype=vector)]
            kernel = intersections(vector)
            out = wp.zeros(lanes, dtype=wp.int32)
        previous = sys.getprofile()
        try:
            sys.setprofile(capture)
            if not kind:
                with wp.Tape() as tape:
                    wp.launch(kernel, dim=lanes, inputs=inputs, outputs=[out])
            else:
                wp.launch(kernel, dim=lanes, inputs=inputs, outputs=[out])
        finally:
            sys.setprofile(previous)
        if selected != {(symbol, ordinal)}:
            raise ValueError(f"Changed contact dispatch {name} {selected}")
        fn = builtin_functions[symbol].overloads[ordinal]
        types_used = ", ".join(f"{k}={types.type_repr(v)}" for k, v in fn.input_types.items())
        writer.writerow([name, "warp." + symbol, ordinal, str(fn.signature), types_used])
        if not kind:
            tape.backward(grads={out: wp.array(samples[:, 13:].copy(), dtype=wp.vec3)})
            result = np.column_stack([out.numpy(), *[x.grad.numpy() for x in inputs]])
            if (result.shape != (lanes, 16) or not np.isfinite(result).all() or np.any(result[:, -1])
                    or not np.all(np.count_nonzero(result[:, 3:15], axis=0))
                    or not np.array_equal(result[6, :3], [.5, .5, 0])):
                raise ValueError("Invalid closest-point or adjoint results")
        else:
            result = out.numpy().copy()
            if set(result) != {0, 1}:
                raise ValueError("No overlap or no miss")
            if kind == 1:
                single = result
            elif np.array_equal(single, result):
                raise ValueError("Missing precision-sensitive cases")
        words(result)
        print("Confirmed", name, symbol, ordinal, "nonzero", np.count_nonzero(result), flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--manifest", type=Path, required=True)
    parser.add_argument("--lanes", type=int, default=257)
    parser.add_argument("--seed", type=int, default=2855771)
    args = parser.parse_args()
    if (wp.__version__ != "1.20.1" or sys.byteorder != "little" or not 0 <= args.seed < 2**32
            or not 64 <= args.lanes <= 1_000_000):
        parser.error("Use little-endian Warp 1.20.1, 64..1000000 contacts and a uint32 seed")
    wp.config.cache_kernels = False
    with wp.ScopedDevice("cpu"), args.output.open("x", encoding="ascii") as stream, \
            args.manifest.open("x", encoding="ascii", newline="") as manifest:
        generate(args, stream, manifest)
