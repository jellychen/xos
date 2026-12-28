"""Check scalar, vector and matrix extraction and the scattered cotangents in Warp 1.20.1."""

import argparse
import csv
from pathlib import Path
import sys

import numpy as np
import warp as wp
from warp._src import types
from warp._src.codegen import Adjoint
from warp._src.context import builtin_functions

MATRIX = types.matrix(shape=(2, 3), dtype=wp.float32)
CASES = (
    ("vector", wp.vec3, float, 4),
    ("row", MATRIX, wp.vec3, 4),
    ("component", MATRIX, float, 4),
    ("matrix", MATRIX, float, 5),
    ("scalar", float, float, 4),
)


def program(name, dtype, result):
    """Select coordinates independently from the component index for each workgroup."""
    @wp.kernel(module="unique", enable_backward=True)
    def extract(x: wp.array2d[dtype], out: wp.array[result]):
        g, reader = wp.tid()
        i = g * 64 + reader
        target = reader % (1 << (2 * (g % 4)))
        phase = g + target
        src = wp.tile_load(x[g], shape=64, storage="shared")
        lane = (17 * phase + 13) % 64
        r = (phase // 3 + g // 64) % 2
        c = (phase + g // 64) % 3
        if wp.static(name == "component"):
            small = wp.tile_reshape(src, shape=(4, 4, 4))
            out[i] = wp.tile_extract(small, lane // 16, lane // 4 % 4, lane % 4, r, c)
        elif wp.static(name == "scalar"):
            large = wp.tile_reshape(src, shape=(2, 2, 2, 2, 4))
            out[i] = wp.tile_extract(large, lane // 32, lane // 16 % 2, lane // 8 % 2, lane // 4 % 2, lane % 4)
        else:
            tile = wp.tile_reshape(src, shape=(2, 4, 4, 2))
            if wp.static(name == "vector"):
                out[i] = wp.tile_extract(tile, lane // 32, lane // 8 % 4, lane // 2 % 4, lane % 2, c)
            elif wp.static(name == "row"):
                out[i] = wp.tile_extract(tile, lane // 32, lane // 8 % 4, lane // 2 % 4, lane % 2, r)
            else:
                out[i] = wp.tile_extract(tile, lane // 32, lane // 8 % 4, lane // 2 % 4, lane % 2, r, c)
    return extract


def generate(args, stream, manifest):
    """Validate the native gather and its pullback against independent indexed arrays."""
    groups = args.lanes // 64
    rng = np.random.default_rng(args.seed)
    print(args.lanes, args.seed, file=stream)
    writer = csv.writer(manifest)
    writer.writerow(["program", "symbol", "ordinal", "signature", "inputs"])
    overloads = builtin_functions["tile_extract"].overloads
    selected = set()

    def capture(frame, event, fn):
        if event == "return" and frame.f_code is Adjoint.resolve_func.__code__ and fn and fn.key == "tile_extract":
            selected.add(overloads.index(fn))

    def words(*arrays):
        packed = np.concatenate([a.reshape(groups, 64, -1) for a in arrays], axis=2)
        packed.view("u4").tofile(stream, sep=" ", format="%u")
        stream.write("\n")

    for name, dtype, result, ordinal in CASES:
        selected.clear()
        raw = rng.standard_normal((groups, 64, *getattr(dtype, "_shape_", ())), dtype="f4")
        # Repeated selections scatter-add in an unspecified order. Binary fractions
        # guarantee the same exact FP32 sum for any permutation of up to 64 weights.
        seed_shape = (args.lanes, *getattr(result, "_shape_", ()))
        seeds = rng.integers(-1024, 1025, size=seed_shape).astype("f4") / np.float32(128)
        x = wp.array(raw, dtype=dtype, requires_grad=True)
        out = wp.zeros(args.lanes, dtype=result, requires_grad=True)
        kernel = program(name, dtype, result)
        previous = sys.getprofile()
        try:
            sys.setprofile(capture)
            with wp.Tape() as tape:
                wp.launch_tiled(kernel, dim=groups, inputs=[x], outputs=[out], block_dim=64)
        finally:
            sys.setprofile(previous)
        if selected != {ordinal}:
            raise ValueError(f"Unexpected overload {name} {selected}")
        tape.backward(grads={out: wp.array(seeds, dtype=result)})
        g, reader = np.divmod(np.arange(args.lanes), 64)
        phase = g + reader % (4 ** (g % 4))
        lane = (17 * phase + 13) % 64
        r, c = (phase // 3 + g // 64) % 2, (phase + g // 64) % 3
        index = (g, lane) + {"vector": (c,), "row": (r,), "component": (r, c),
                             "matrix": (r, c), "scalar": ()}[name]
        adj = np.zeros_like(raw)
        np.add.at(adj, index, seeds)
        if not np.array_equal(raw[index], out.numpy()) or not np.array_equal(adj, x.grad.numpy()):
            raise ValueError(f"Incorrect Warp result or adjoint {name}")
        fn = overloads[ordinal]
        params = ", ".join(f"{k}={types.type_repr(v)}" for k, v in fn.input_types.items())
        writer.writerow([name, "warp.tile_extract", ordinal, str(fn.signature), params])
        print("Confirmed", name, ordinal, flush=True)
        print(name, file=stream)
        words(raw, seeds)
        words(out.numpy(), x.grad.numpy())


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--manifest", type=Path, required=True)
    parser.add_argument("--lanes", type=int, default=512)
    parser.add_argument("--seed", type=int, default=3967129)
    args = parser.parse_args()
    if (wp.__version__ != "1.20.1" or sys.byteorder != "little" or not 0 <= args.seed < 2**32
            or not 512 <= args.lanes <= 1_000_000 or args.lanes % 64):
        parser.error("Use little-endian Warp 1.20.1, 512..1000000 lanes in groups of 64 and a uint32 seed")
    wp.config.cache_kernels = False
    wp.config.enable_cpu_blocks = True
    with wp.ScopedDevice("cpu"), args.output.open("x", encoding="ascii") as stream, \
            args.manifest.open("x", encoding="ascii", newline="") as manifest:
        generate(args, stream, manifest)
