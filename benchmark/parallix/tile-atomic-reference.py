"""Record cooperative atomic updates, previous values and cotangents on Warp 1.20.1 CPU."""

import argparse
import csv
from pathlib import Path
import sys

import numpy as np
import warp as wp
from warp._src import types
from warp._src.codegen import Adjoint
from warp._src.context import builtin_functions

# Name, shape, offset, indexed axis (-1 for direct), actual Warp ordinal.
CASES = (
    ("scalar", (64,), (2,), -1, 1),
    ("short", (35,), (7,), -1, 1),
    ("tuple", (64,), (1,), -1, 0),
    ("plane", (8, 8), (1, 2), -1, 0),
    ("unchecked", (8, 8), (0, 0), -1, 0),
    ("cube", (4, 4, 4), (1, 0, 1), -1, 0),
    ("hyper", (2, 4, 4, 2), (0, 1, 0, 1), -1, 0),
    ("mapped", (64,), (1,), 0, 0),
    ("rows", (8, 8), (0, 1), 0, 0),
    ("columns", (8, 8), (1, 1), 1, 0),
    ("middle", (4, 4, 4), (0, 1, 0), 1, 0),
    ("last", (2, 4, 4, 2), (0, 0, 1, 0), 3, 0),
    ("repeat", (64,), (0,), 0, 0),
)


def program(name, shape, offset, axis):
    """Each block owns a distinct destination so clipping never leaks into a neighbor."""
    rank = len(shape)
    count = int(np.prod(shape))
    first = offset[0]
    length = shape[axis]
    array = wp.array(dtype=float, ndim=min(4, rank + 1))

    @wp.kernel(module="unique", enable_backward=True)
    def update(x: wp.array2d[float], indices: wp.array2d[int], y: array, out: wp.array2d[float]):
        g, lane = wp.tid()
        raw = wp.tile_load(x[g], shape=count)
        if wp.static(rank == 1):
            source = raw * 2.0
        elif wp.static(rank == 2):
            source = wp.tile_reshape(raw * 2.0, shape=(8, 8))
        elif wp.static(rank == 3):
            source = wp.tile_reshape(raw * 2.0, shape=(4, 4, 4))
        else:
            source = wp.tile_reshape(raw * 2.0, shape=(2, 4, 4, 2))
        if wp.static(axis >= 0):
            mapping = wp.tile_load(indices[g], shape=length, storage="shared")
            if wp.static(rank == 4):
                prior = wp.tile_atomic_add_indexed(y, mapping, source, offset=(g * 2, 0, 1, 0), axis=3)
            elif wp.static(rank == 3):
                prior = wp.tile_atomic_add_indexed(y[g], mapping, source, offset=(0, 1, 0), axis=1)
            elif wp.static(rank == 2):
                prior = wp.tile_atomic_add_indexed(y[g], mapping, source, offset=(first, 1), axis=axis)
            else:
                prior = wp.tile_atomic_add_indexed(y[g], mapping, source, offset=(first,), axis=0)
        elif wp.static(name == "scalar"):
            prior = wp.tile_atomic_add(y[g], source, offset=2)
        elif wp.static(name == "short"):
            prior = wp.tile_atomic_add(y[g], source, offset=7)
        elif wp.static(name == "unchecked"):
            prior = wp.tile_atomic_add(y[g], source, offset=(0, 0), bounds_check=False)
        elif wp.static(rank == 4):
            prior = wp.tile_atomic_add(y, source, offset=(g * 2, 1, 0, 1))
        elif wp.static(rank == 3):
            prior = wp.tile_atomic_add(y[g], source, offset=(1, 0, 1))
        elif wp.static(rank == 2):
            prior = wp.tile_atomic_add(y[g], source, offset=(1, 2))
        else:
            prior = wp.tile_atomic_add(y[g], source, offset=(1,))
        wp.tile_store(out[g], wp.tile_reshape(prior, shape=(count,)))
    return update


def check(case, x, indices, before, seed, after, old, slope):
    """Rebuild the destination map independently, accumulating collisions in exact fractions."""
    name, shape, offset, axis, _ = case
    groups = len(x)
    g = np.arange(groups)[:, None]
    lanes = np.arange(int(np.prod(shape)))
    target = (64,) if len(shape) == 1 else shape
    address = np.zeros((groups, len(lanes)), dtype=np.int64)
    valid = np.ones_like(address, dtype=bool)
    for i, coord in enumerate(np.unravel_index(lanes, shape)):
        mapped = indices[:, coord] if axis == i else coord
        digit = mapped + offset[i]
        valid &= (digit >= 0) & (digit < target[i])
        address = address * target[i] + digit
    safe = np.where(valid, address, 0)
    expected = before.copy()
    np.add.at(expected, (g, safe), np.where(valid, 2 * x[:, lanes], 0))
    previous = np.zeros_like(x)
    previous[:, lanes] = np.where(valid, before[g, safe], 0)
    if name == "repeat":
        # Four equal contributions per slot. Only the order within each slot is unspecified.
        previous += (np.arange(64) % 4).astype("f4") * np.float32(.5)
        old.reshape(groups, 16, 4).sort(axis=2)
    grad = np.zeros_like(x)
    grad[:, lanes] = np.where(valid, 2 * seed[g, safe], 0)
    for label, observed, wanted in (("array", after, expected), ("old", old, previous), ("gradient", slope, grad)):
        if not np.array_equal(observed, wanted):
            i = tuple(np.argwhere(observed != wanted)[0])
            raise ValueError(f"{name} {label} {i} {observed[i]} != {wanted[i]}")


def generate(args, stream, manifest):
    """Trace the overload actually called and verify that backward never replays an update."""
    groups = args.lanes // 64
    rng = np.random.default_rng(args.seed)
    print(args.lanes, args.seed, file=stream)
    writer = csv.writer(manifest)
    writer.writerow(["program", "symbol", "ordinal", "signature", "inputs"])
    selected = set()

    def capture(frame, event, fn):
        if event == "return" and frame.f_code is Adjoint.resolve_func.__code__ and fn and fn.key in (
                "tile_atomic_add", "tile_atomic_add_indexed"):
            selected.add((fn.key, builtin_functions[fn.key].overloads.index(fn)))

    def words(*arrays):
        np.stack([a.view("u4") for a in arrays], axis=2).tofile(stream, sep=" ", format="%u")
        stream.write("\n")

    for case in CASES:
        name, shape, offset, axis, ordinal = case
        selected.clear()
        dest = (groups, 64) if len(shape) == 1 else (groups, *shape)
        if len(shape) == 4:
            dest = (groups * shape[0], *shape[1:])
        x, before, seed = rng.standard_normal((3, groups, 64), dtype="f4")
        indices = np.zeros((groups, 64), dtype="i4")
        if name == "repeat":
            indices[:] = np.arange(64) // 4
            before[:] = rng.integers(-512, 513, size=before.shape) / 16
            x.fill(.25)
        elif axis >= 0:
            width = shape[axis]
            mapping = np.arange(width, dtype="i4")
            mapping[0] = -1
            if width > 2:
                mapping[-1] = width
            indices[:, :width] = rng.permuted(np.tile(mapping, (groups, 1)), axis=1)
        source = wp.array(x, requires_grad=True)
        table = wp.array(indices)
        target = wp.array(before.reshape(dest).copy(), requires_grad=True)
        previous = wp.zeros(x.shape, dtype=float, requires_grad=True)
        kernel = program(name, shape, offset, axis)
        profiler = sys.getprofile()
        try:
            sys.setprofile(capture)
            with wp.Tape() as tape:
                wp.launch_tiled(kernel, dim=groups, inputs=[source, table], outputs=[target, previous], block_dim=64)
        finally:
            sys.setprofile(profiler)
        symbol = "tile_atomic_add_indexed" if axis >= 0 else "tile_atomic_add"
        if selected != {(symbol, ordinal)}:
            raise ValueError(f"{name} selected {selected}")
        after = target.numpy().reshape(x.shape).copy()
        old = previous.numpy().copy()
        tape.backward(grads={target: wp.array(seed.reshape(dest).copy()), previous: wp.full(x.shape, value=41.0)})
        if not np.array_equal(after.view("u4"), target.numpy().reshape(x.shape).view("u4")):
            raise ValueError(f"Backward changed the destination in {name}")
        if not np.array_equal(seed, target.grad.numpy().reshape(x.shape)):
            raise ValueError(f"Destination gradient changed in {name}")
        slope = source.grad.numpy().copy()
        check(case, x, indices, before, seed, after, old, slope)
        fn = builtin_functions[symbol].overloads[ordinal]
        params = ", ".join(f"{k}={types.type_repr(v)}" for k, v in fn.input_types.items())
        writer.writerow([name, "warp." + symbol, ordinal, str(fn.signature), params])
        print("Confirmed", name, symbol, ordinal, flush=True)
        print(name, file=stream)
        words(x, indices, before, seed)
        words(after, old, slope)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--manifest", type=Path, required=True)
    parser.add_argument("--lanes", type=int, default=512)
    parser.add_argument("--seed", type=int, default=3543421)
    args = parser.parse_args()
    if (wp.__version__ != "1.20.1" or sys.byteorder != "little" or not 0 <= args.seed < 2**32
            or not 512 <= args.lanes <= 1_000_000 or args.lanes % 64):
        parser.error("Use little-endian Warp 1.20.1, 512..1000000 lanes in groups of 64 and a uint32 seed")
    wp.config.cache_kernels = False
    wp.config.enable_cpu_blocks = True
    with wp.ScopedDevice("cpu"), args.output.open("x", encoding="ascii") as stream, \
            args.manifest.open("x", encoding="ascii", newline="") as manifest:
        generate(args, stream, manifest)
