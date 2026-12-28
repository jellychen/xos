"""Trace rectangular FP32 tile products, scaled updates and complex rejection in Warp 1.20.1."""

import argparse
import csv
from pathlib import Path
import sys

import numpy as np
import warp as wp
from warp._src import types
from warp._src.codegen import Adjoint
from warp._src.context import builtin_functions

CASES = (
    ("scalar", 1, 1, 1, False, 1., 0.),
    ("outer", 8, 1, 8, False, 1., 0.),
    ("wide", 1, 1, 64, False, 1., 0.),
    ("tall", 64, 1, 1, False, 1., 0.),
    ("inner", 1, 64, 1, False, 1., 0.),
    ("scaled", 3, 7, 5, False, -1.3, 0.),
    ("full", 8, 8, 8, False, 1., 0.),
    ("transposed", 4, 9, 6, False, 1., 0.),
    ("add", 8, 8, 8, True, 1., 1.),
    ("subtract", 2, 11, 5, True, .5, -1.3),
    ("blend", 5, 3, 12, True, -1.3, .7),
    ("zero", 3, 13, 4, True, -1.3, 0.),
    ("negative-zero", 6, 7, 8, True, 1., -0.),
    ("zero-product", 7, 8, 6, True, 0., -.25),
    ("view", 2, 31, 2, True, -.375, .875),
    ("empty", 7, 4, 9, True, -.5, 0.),
)


def program(name, m, k, n, update, alpha, beta):
    """Use explicit dimensions so each generated function exercises one real overload."""
    transpose = name in ("transposed", "view")
    empty = name == "empty"

    @wp.kernel(module="unique", enable_backward=True)
    def run(x: wp.array3d[float], y: wp.array3d[float], z: wp.array3d[float], result: wp.array3d[float]):
        g = wp.tid()
        if wp.static(transpose):
            a = wp.tile_transpose(wp.tile_load(x[g], shape=(k, m)))
            b = wp.tile_transpose(wp.tile_load(y[g], shape=(n, k)))
        else:
            a = wp.tile_load(x[g], shape=(m, k))
            b = wp.tile_load(y[g], shape=(k, n))
        if wp.static(update):
            if wp.static(empty):
                c = wp.tile_empty(shape=(m, n), dtype=float)
            else:
                c = wp.tile_load(z[g], shape=(m, n))
            wp.tile_matmul(a, b, c, alpha=alpha, beta=beta)
        else:
            c = wp.tile_matmul(a, b, alpha=alpha)
        wp.tile_store(result[g], c)
    return run


def unsupported(dtype, update):
    """Compile both error-only forms for each registered complex element precision."""
    @wp.kernel(module="unique")
    def reject(x: wp.array2d[dtype], y: wp.array2d[dtype], z: wp.array2d[dtype]):
        a = wp.tile_load(x, shape=(2, 3))
        b = wp.tile_load(y, shape=(3, 4))
        if wp.static(update):
            c = wp.tile_load(z, shape=(2, 4))
            wp.tile_matmul(a, b, c)
        else:
            c = wp.tile_matmul(a, b)
        wp.tile_store(z, c)

    args = [wp.zeros(shape, dtype=dtype) for shape in ((2, 3), (3, 4), (2, 4))]
    try:
        wp.launch_tiled(reject, dim=1, inputs=args, block_dim=64)
    except TypeError as error:
        text = str(error)
        if "tile_matmul() does not support complex tiles" not in text:
            raise
        return text[text.index("tile_matmul() does not support complex tiles"):].strip()
    raise ValueError("Unexpected complex product")


def generate(args, stream, manifest):
    """Keep rejection evidence separate from numeric results, including gradient words."""
    groups = args.lanes // 64
    rng = np.random.default_rng(args.seed)
    print(args.lanes, args.seed, file=stream)
    writer = csv.writer(manifest)
    writer.writerow(["program", "symbol", "ordinal", "signature", "inputs", "error"])
    overloads = builtin_functions["tile_matmul"].overloads
    selected = set()

    def capture(frame, event, fn):
        if event == "return" and frame.f_code is Adjoint.resolve_func.__code__ and fn and fn.key == "tile_matmul":
            selected.add(overloads.index(fn))

    def trace(name, ordinal, action):
        selected.clear()
        previous = sys.getprofile()
        try:
            sys.setprofile(capture)
            error = action()
        finally:
            sys.setprofile(previous)
        if selected != {ordinal}:
            raise ValueError(f"Unexpected overload {name} {selected}")
        fn = overloads[ordinal]
        params = ", ".join(f"{k}={types.type_repr(v)}" for k, v in fn.input_types.items())
        writer.writerow([name, "warp.tile_matmul", ordinal, str(fn.signature), params, error])
        print("Confirmed", name, ordinal, error or "", flush=True)

    def words(*arrays):
        packed = np.zeros((groups, 64, len(arrays)), dtype="u4")
        for i, array in enumerate(arrays):
            column = array.reshape(groups, -1).view("u4")
            packed[:, :column.shape[1], i] = column
        packed.tofile(stream, sep=" ", format="%u")
        stream.write("\n")

    for dtype, bits in ((wp.vec2h, 16), (wp.vec2f, 32), (wp.vec2d, 64)):
        for update in (True, False):
            name = ("update" if update else "return") + str(bits)
            trace(name, 2 if update else 3, lambda: unsupported(dtype, update))

    for case in CASES:
        name, m, k, n, update, alpha, beta = case
        a, b, c, seed = [rng.uniform(-2, 2, (groups, r, s)).astype("f")
                          for r, s in ((m, k), (k, n), (m, n), (m, n))]
        a[0], b[1], seed[2] = 0, 0, 0
        if k >= 2:
            # The second multiply must not be rounded before cancelling -1.
            a[3], b[3] = 0, 0
            a[3, 0, :2] = [-1, 1.0000001192092896]
            b[3, :2, 0] = [1, .9999998807907104]
        if update and not beta:
            c[::2], c[1::2] = np.nan, np.inf
        if name in ("transposed", "view"):
            a, b = a.transpose(0, 2, 1).copy(), b.transpose(0, 2, 1).copy()
        x, y, z = [wp.array(data, requires_grad=True) for data in (a, b, c)]
        out = wp.zeros((groups, m, n), dtype=float, requires_grad=True)
        kernel = program(*case)
        with wp.Tape() as tape:
            trace(name, 0 if update else 1,
                  lambda: wp.launch_tiled(kernel, dim=groups, inputs=[x, y, z], outputs=[out], block_dim=64))
        result = out.numpy().copy()
        tape.backward(grads={out: wp.array(seed)})
        slopes = [v.grad.numpy().copy() for v in (x, y, z)]
        if not np.isfinite(result).all() or not all(np.isfinite(v).all() for v in slopes):
            raise ValueError("Non-finite matrix result")
        if not np.array_equal(slopes[2], seed * np.float32(beta)):
            raise ValueError("Incorrect accumulator gradient")
        if name == "full" and result[3, 0, 0] != -(2.**-46):
            raise ValueError("Expected a fused dot product")
        print(name, file=stream)
        words(a, b, c, seed)
        words(result, *slopes)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--manifest", type=Path, required=True)
    parser.add_argument("--lanes", type=int, default=512)
    parser.add_argument("--seed", type=int, default=791621)
    args = parser.parse_args()
    if (wp.__version__ != "1.20.1" or sys.byteorder != "little" or not 0 <= args.seed < 2**32
            or not 512 <= args.lanes <= 1_000_000 or args.lanes % 64):
        parser.error("Use little-endian Warp 1.20.1, 512..1000000 lanes in groups of 64 and a uint32 seed")
    wp.config.cache_kernels = False
    with wp.ScopedDevice("cpu"), args.output.open("x", encoding="ascii") as stream, \
            args.manifest.open("x", encoding="ascii", newline="") as manifest:
        generate(args, stream, manifest)
