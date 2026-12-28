"""Generate ordered spatial hash traversals and trace Warp 1.20.1 overload selection."""

import argparse
import csv
from pathlib import Path
import sys

import numpy as np
import warp as wp
from warp._src import types
from warp._src.codegen import Adjoint
from warp._src.context import builtin_functions


def program(vector, scalar, filtered):
    """Compile an independent cursor for each precision and filter signature."""
    @wp.kernel(module="unique", enable_backward=False)
    def run(grid: wp.uint64, points: wp.array(dtype=vector), centers: wp.array(dtype=vector),
            radii: wp.array(dtype=scalar), labels: wp.array(dtype=wp.int32),
            output: wp.array2d(dtype=wp.int32)):
        i = wp.tid()
        slot = i % points.shape[0]
        output[i, 0] = wp.hash_grid_point_id(grid, slot)
        p = centers[i]
        r = radii[i]
        if wp.static(filtered):
            cursor = wp.hash_grid_query(grid, p, r, labels[i])
        else:
            cursor = wp.hash_grid_query(grid, p, r)
        j = int(-1)
        count = int(0)
        exact = int(0)
        while wp.hash_grid_query_next(cursor, j):
            output[i, count + 5] = j + 1
            count += 1
            d = points[j] - p
            if wp.dot(d, d) <= r * r:
                exact += 1
        output[i, 1] = count
        output[i, 2] = j + 1
        output[i, 3] = int(wp.hash_grid_query_next(cursor, j))
        output[i, 4] = exact

    return run


def words(values):
    """Represent half and single as one word and doubles as low/high pairs."""
    values = np.ascontiguousarray(values)
    if values.dtype.itemsize == 2:
        return values.view("u2").astype("u4").ravel()
    return values.view("u4").ravel()


def generate(args, stream, manifest):
    """Keep cases reproducible, with fresh runtime resolution for each typed kernel."""
    rng = np.random.default_rng(args.seed)
    n = 37 if args.lanes == 67 else 113
    labels = np.array([-2147483648, -1, 0, 1, 7, 2147483647], dtype="i4")
    writer = csv.writer(manifest)
    writer.writerow(["program", "symbol", "ordinal", "signature", "inputs"])
    precisions = [(wp.vec3, wp.float32, "f4"), (wp.vec3h, wp.float16, "f2"), (wp.vec3d, wp.float64, "f8")]
    for precision, (vector, scalar, dtype) in enumerate(precisions):
        kernels = {}
        grid = wp.HashGrid(5, 3, 2, dtype=scalar)
        for grouped in (True, False):
            width = 0.37 if grouped else 0.5
            source = rng.uniform(-3, 3, (n, 3))
            source[:8] = [[0, 0, 0], [-0.0, 0, 0], [width, 0, 0], [-width, 0, 0],
                          [width * 5, 0, 0], [0, width * 3, 0], [0, 0, -width * 2], [0, 0, 0]]
            source[8:14] = [[0, 0, 0]] * 6
            source[14:17, 0] = [65504, -65504, -2.0**-24]
            if precision == 2:
                source[17:21] = [[np.nextafter(width, 0), 0, 0], [np.nextafter(-width, -2), 0, 0],
                                 [2**27 + 0.25, 0, 0], [-(2**28) - 0.25, 0, 0]]
            base = source.astype("f8" if precision == 2 else "f4")
            groups = rng.choice(labels, n)
            groups[8:14] = labels
            points = wp.array(base.astype(dtype), dtype=vector)
            grid.build(points, width, groups=wp.array(groups) if grouped else None)
            centers = rng.uniform(-6, 6, (args.lanes, 3)).astype(dtype)
            centers[:n] = base.astype(dtype)
            radii = rng.uniform(0, 0.95, args.lanes).astype(dtype)
            radii[:21] = 0
            radii[21:26] = [1, 2, 16, 0.001, 0.37]
            radii[26::29] = 9
            filters = rng.choice(labels, args.lanes)
            filters[:n] = groups
            filters[25::31] = 33
            inputs = [grid.id, points, wp.array(centers, dtype=vector), wp.array(radii), wp.array(filters)]
            for filtered in (False, True):
                key = f"{dtype}_{int(grouped)}_{int(filtered)}"
                if grouped:
                    kernels[filtered] = program(vector, scalar, filtered)
                kernel = kernels[filtered]
                result = wp.zeros((args.lanes, n + 5), dtype=wp.int32)
                selected = set()

                def capture(frame, event, fn):
                    if event == "return" and frame.f_code is Adjoint.resolve_func.__code__ and fn and fn.key.startswith("hash_grid_"):
                        base_fn = fn.generic_parent if fn.generic_parent is not None else fn
                        selected.add((fn.key, builtin_functions[fn.key].overloads.index(base_fn)))

                previous = sys.getprofile()
                try:
                    sys.setprofile(capture)
                    wp.launch(kernel, dim=args.lanes, inputs=inputs, outputs=[result])
                finally:
                    sys.setprofile(previous)
                expected = {("hash_grid_query", precision * 2 + int(filtered)),
                            ("hash_grid_query_next", precision), ("hash_grid_point_id", 0)}
                if not grouped:
                    # Replaying the same compiled kernel on a rebuilt grid does not resolve types again.
                    if selected and selected != expected:
                        raise ValueError(f"Changed replay overloads {selected}")
                    selected = set()
                elif selected != expected:
                    raise ValueError(f"Wrong overloads {key} {selected}")
                for symbol, ordinal in sorted(selected):
                    fn = builtin_functions[symbol].overloads[ordinal]
                    if fn.is_differentiable:
                        raise ValueError("Changed hash grid derivative flag")
                    types_used = ", ".join(f"{k}={types.type_repr(v)}" for k, v in fn.input_types.items())
                    writer.writerow([key, "warp." + symbol, ordinal, str(fn.signature), types_used])
                values = result.numpy()
                if (values[:, 1] > n).any() or values[:, 3].any():
                    raise ValueError("Unexpected Warp cursor termination")
                print(key, n, args.lanes, args.seed, file=stream)
                for data in (base, groups, centers, radii, filters, values):
                    words(data).tofile(stream, sep=" ", format="%u")
                    stream.write("\n")
                print("Confirmed", key, sorted(selected), values.size, flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--manifest", type=Path, required=True)
    parser.add_argument("--lanes", type=int, default=67)
    parser.add_argument("--seed", type=int, default=1586001091)
    args = parser.parse_args()
    if (wp.__version__ != "1.20.1" or sys.byteorder != "little" or not 0 <= args.seed < 2**32
            or (args.lanes != 67 and not 113 <= args.lanes <= 16384)):
        parser.error("Use little-endian Warp 1.20.1, 67 or 113..16384 lanes, and a uint32 seed")
    wp.config.cache_kernels = False
    with wp.ScopedDevice("cpu"), args.output.open("x", encoding="ascii") as stream, \
            args.manifest.open("x", encoding="ascii", newline="") as manifest:
        generate(args, stream, manifest)


if __name__ == "__main__":
    main()
