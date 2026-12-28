"""Record complex transforms and seeded input gradients on Warp 1.20.1 CPU."""

import argparse
import csv
import math
from pathlib import Path
import sys

import numpy as np
import warp as wp
from warp._src import types
from warp._src.codegen import Adjoint
from warp._src.context import builtin_functions

SHAPES = ((1, 1), (3, 2), (2, 4), (2, 2, 8), (1, 3, 16), (2, 32), (1, 64),
          (4, 3), (2, 5), (1, 2, 7), (2, 9), (2, 15), (1, 17), (1, 31), (1, 63))


def program(op, shape):
    """Run the selected in-place operator on one independent tile per batch entry."""
    forward = op == "fft"
    rank = len(shape) + 1
    a, b, c = (*shape, 1)[:3]

    @wp.kernel(module="unique", enable_backward=True)
    def run(x: wp.array(dtype=wp.vec2f, ndim=rank), y: wp.array(dtype=wp.vec2f, ndim=rank)):
        g = wp.tid()
        if wp.static(rank == 3):
            tile = wp.tile_load(x[g], shape=(a, b), storage="register")
        else:
            tile = wp.tile_load(x[g], shape=(a, b, c), storage="register")
        if wp.static(forward):
            wp.tile_fft(tile)
        else:
            wp.tile_ifft(tile)
        wp.tile_store(y[g], tile)
    return run


def generate(args, stream, manifest):
    """Validate each sign and scaling independently before saving the raw Warp words."""
    groups = args.lanes // 64
    rng = np.random.default_rng(args.seed)
    print(args.lanes, args.seed, file=stream)
    writer = csv.writer(manifest)
    writer.writerow(["program", "symbol", "ordinal", "signature", "inputs"])
    selected = set()

    def capture(frame, event, fn):
        if (event == "return" and frame.f_code is Adjoint.resolve_func.__code__ and fn
                and fn.key in ("tile_fft", "tile_ifft")):
            selected.add((fn.key, builtin_functions[fn.key].overloads.index(fn)))

    def words(x, y):
        pairs = np.zeros((groups, 64, 4), dtype="u4")
        pairs[:, :math.prod(shape), :2] = x.reshape(groups, -1, 2).view("u4")
        pairs[:, :math.prod(shape), 2:] = y.reshape(groups, -1, 2).view("u4")
        pairs.tofile(stream, sep=" ", format="%u")
        stream.write("\n")

    def check(x, y, forward):
        values = x.view("complex64")[..., 0].astype("complex128")
        expected = np.fft.fft(values) if forward else np.fft.ifft(values) * shape[-1]
        actual = y.view("complex64")[..., 0]
        np.testing.assert_allclose(actual, expected, atol=0.000025 * shape[-1], rtol=0.00002)

    for shape in SHAPES:
        for mode in ("fft", "ifft"):
            name = mode + "-" + "x".join(map(str, shape))
            key = "tile_" + mode
            data, seed = rng.uniform(-2, 2, (2, groups, *shape, 2)).astype("f")
            data[0] = 0
            data[0, ..., shape[-1] // 2, :] = [1, -0.5]
            data[1] = [0.5, 0.25]
            data[2, ..., 1] = 0
            data[3, ..., 0] = 0
            seed[0, ..., 0] = 0
            seed[1, ..., 1] = 0
            seed[2] = 0
            seed[2, ..., -1, :] = [1, 1]
            x = wp.array(data, dtype=wp.vec2f, requires_grad=True)
            y = wp.zeros_like(x, requires_grad=True)
            kernel = program(mode, shape)
            selected.clear()
            previous = sys.getprofile()
            try:
                sys.setprofile(capture)
                with wp.Tape() as tape:
                    wp.launch_tiled(kernel, dim=groups, inputs=[x], outputs=[y], block_dim=1)
            finally:
                sys.setprofile(previous)
            if selected != {(key, 0)}:
                raise ValueError(f"Unexpected overload {name} {selected}")
            fn = builtin_functions[key].overloads[0]
            params = ", ".join(f"{k}={types.type_repr(v)}" for k, v in fn.input_types.items())
            writer.writerow([name, "warp." + key, 0, str(fn.signature), params])
            result = y.numpy().copy()
            tape.backward(grads={y: wp.array(seed, dtype=wp.vec2f)})
            gradient = x.grad.numpy().copy()
            check(data, result, mode == "fft")
            check(seed, gradient, mode == "ifft")
            print(name, file=stream)
            words(data, seed)
            words(result, gradient)
            print("Confirmed", name, result.size + gradient.size, flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--manifest", type=Path, required=True)
    parser.add_argument("--lanes", type=int, default=512)
    parser.add_argument("--seed", type=int, default=9650911)
    args = parser.parse_args()
    if (wp.__version__ != "1.20.1" or sys.byteorder != "little" or not 0 <= args.seed < 2**32
            or not 512 <= args.lanes <= 1_000_000 or args.lanes % 64):
        parser.error("Use little-endian Warp 1.20.1, 512..1000000 lanes in groups of 64 and a uint32 seed")
    wp.config.cache_kernels = False
    with wp.ScopedDevice("cpu"), args.output.open("x", encoding="ascii") as stream, \
            args.manifest.open("x", encoding="ascii", newline="") as manifest:
        generate(args, stream, manifest)
