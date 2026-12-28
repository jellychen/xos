"""Trace cooperative stack lifetimes and shaped random draws on Warp 1.20.1 CPU."""

import argparse
import csv
from pathlib import Path
import sys

import numpy as np
import warp as wp
from warp._src import types
from warp._src.codegen import Adjoint
from warp._src.context import builtin_functions

FORMATS = ("int32", "uint32", "float32", "float16", "bfloat16", "float64", "int64",
           "uint64", "int16", "uint16", "int8", "uint8")
STACK = tuple(("tile_stack" + suffix, 0) for suffix in ("", "_push", "_pop", "_count", "_clear"))
RANDOM = tuple(("tile_rand" + suffix, ordinal) for suffix in "if" for ordinal in (0, 2))


def stack(dtype):
    """Exercise saturation, two consecutive pops, reuse and clear on every scalar format."""
    @wp.kernel(module="unique", enable_backward=False)
    def program(data: wp.array2d[dtype], mask: wp.array[int], out: wp.array2d[dtype],
                slots: wp.array2d[int]):
        group, lane = wp.tid()
        i = group * 64 + lane
        s = wp.tile_stack(capacity=73, dtype=dtype)
        slots[i, 0] = wp.tile_stack_push(s, data[i, 0], mask[i] != 0)
        slots[i, 1] = wp.tile_stack_count(s)
        slots[i, 2] = wp.tile_stack_push(s, data[i, 1], True)
        slots[i, 3] = wp.tile_stack_count(s)
        a, x = wp.tile_stack_pop(s)
        out[i, 0] = a
        slots[i, 4] = x
        slots[i, 5] = wp.tile_stack_count(s)
        b, y = wp.tile_stack_pop(s)
        out[i, 1] = b
        slots[i, 6] = y
        slots[i, 7] = wp.tile_stack_count(s)
        slots[i, 8] = wp.tile_stack_push(s, data[i, 1], True)
        wp.tile_stack_clear(s)
        c, z = wp.tile_stack_pop(s)
        out[i, 2] = c
        slots[i, 9] = z
        slots[i, 10] = wp.tile_stack_count(s)
    return program


@wp.kernel(module="unique", enable_backward=False)
def draws(seeds: wp.array[int], a: wp.array2d[int], b: wp.array2d[int],
          c: wp.array2d[float], d: wp.array2d[float]):
    g, lane = wp.tid()
    rng = wp.rand_init(seeds[g])
    wp.tile_store(a, wp.tile_randi((8, 8), rng), offset=(g * 8, 0))
    wp.tile_store(b, wp.tile_randi((3, 5), rng, -27, 6), offset=(g * 3, 0))
    wp.tile_store(c, wp.tile_randf((4, 16), rng), offset=(g * 4, 0))
    wp.tile_store(d, wp.tile_randf((7, 9), rng, -2.0, 2.0), offset=(g * 7, 0))


def ordered(raw, mask, positions, values):
    """Relabel the independent push/pop waves by slot, preserving payloads and original masks."""
    # Warp explicitly leaves simultaneous lane order unspecified. Keep enabled
    # lanes fixed and supply their inputs in Warp slot order on Parallix.
    for start in range(0, len(raw), 64):
        rows = slice(start, start + 64)
        data, slots, payload = raw[rows], positions[rows], values[rows]
        enabled = np.flatnonzero(mask[rows])
        if not np.array_equal(enabled, np.flatnonzero(slots[:, 0] >= 0)):
            raise ValueError("Enabled lane mismatch")
        first = len(enabled)
        size = min(first + 64, 73)
        for col, active, low, end in ((0, enabled, 0, first), (2, np.arange(64), first, size),
                                      (8, np.arange(64), 0, 64)):
            order = active[slots[active, col].view("u4").argsort(kind="stable")]
            slots[active, col] = slots[order, col]
            if col != 8:
                data[active, col // 2] = data[order, col // 2]
            if not np.array_equal(slots[active[:end-low], col], np.arange(low, end)):
                raise ValueError("Noncontiguous Warp push")
            if np.any(slots[active[end-low:], col] != -1):
                raise ValueError("Missing stack overflow")
        for col, low, end in ((4, size - 64, size), (6, 0, size - 64), (9, 0, 0)):
            order = (-slots[:, col]).argsort(kind="stable")
            slots[:, col] = slots[order, col]
            field = {4: 0, 6: 1, 9: 2}[col]
            payload[:, field] = payload[order, field]
            if (not np.array_equal(slots[:end-low, col], np.arange(end-1, low-1, -1))
                    or np.any(slots[end-low:, col] != -1) or np.any(payload[end-low:, field])):
                raise ValueError("Invalid pop or empty value")
        stored = np.concatenate([data[enabled, 0], data[:size-first, 1]])
        if (np.any(slots[:, [1, 3, 5, 7, 10]] != [first, size, size - 64, 0, 0])
                or not np.array_equal(np.r_[payload[:, 0], payload[:size-64, 1]], stored[::-1])):
            raise ValueError("Warp count or payload mismatch")


def generate(args, stream, manifest):
    """Record raw bits, including signed integer slots and unmodified floating payloads."""
    lanes = args.lanes
    groups = lanes // 64
    rng = np.random.default_rng(args.seed)
    print(lanes, args.seed, file=stream)
    writer = csv.writer(manifest)
    writer.writerow(["program", "symbol", "ordinal", "signature", "inputs"])
    selected = set()

    def capture(frame, event, fn):
        if (event == "return" and frame.f_code is Adjoint.resolve_func.__code__ and fn
                and fn.key.startswith(("tile_stack", "tile_rand"))):
            selected.add((fn.key, builtin_functions[fn.key].overloads.index(fn)))

    def launch(kernel, args, targets, name):
        selected.clear()
        previous = sys.getprofile()
        try:
            sys.setprofile(capture)
            wp.launch_tiled(kernel, dim=[groups], inputs=args, block_dim=64)
        finally:
            sys.setprofile(previous)
        if selected != set(targets):
            raise ValueError(f"Changed dispatch {name} {selected}")
        if name in (FORMATS[0], "random"):
            for symbol, ordinal in targets:
                fn = builtin_functions[symbol].overloads[ordinal]
                params = ", ".join(f"{k}={types.type_repr(v)}" for k, v in fn.input_types.items())
                writer.writerow([name, "warp." + symbol, ordinal, str(fn.signature), params])

    def words(data):
        np.ascontiguousarray(data).view("u4").tofile(stream, sep=" ", format="%u")
        stream.write("\n")

    for name in FORMATS:
        dtype = getattr(wp, name)
        size = types.type_size_in_bytes(dtype)
        storage = getattr(wp, f"uint{8 * size}")
        raw = rng.integers(2**(8 * size), size=(lanes, 2), dtype=f"u{size}")
        raw[:4, 1] = [0, 1, 2**(8 * size - 1), 2**(8 * size) - 1]
        mask = rng.integers(2, size=lanes, dtype="i4")
        mask[:64], mask[64:128], mask[128:192] = 0, 1, np.arange(64) % 2
        data = wp.array(raw, dtype=storage).view(dtype)
        out = wp.zeros((lanes, 3), dtype=storage).view(dtype)
        slots = wp.full((lanes, 11), -2, dtype=int)
        launch(stack(dtype), [data, wp.array(mask), out, slots], STACK, name)
        values = out.view(storage).numpy().copy()
        positions = slots.numpy().copy()
        ordered(raw, mask, positions, values)
        values = values.astype("u8" if size == 8 else "u4").view("u4")
        print(name, file=stream)
        words(np.column_stack([raw.astype("u8" if size == 8 else "u4").view("u4").reshape(lanes, -1),
                               mask.view("u4")]))
        words(np.column_stack([positions.view("u4"), values]))
        print("Confirmed", name, flush=True)

    seeds = rng.integers(2**32, size=groups, dtype="u4")
    outputs = [wp.zeros((groups * r, s), dtype=t) for r, s, t in
               ((8, 8, int), (3, 5, int), (4, 16, float), (7, 9, float))]
    launch(draws, [wp.array(seeds.view("i4")), *outputs], RANDOM, "random")
    result = np.zeros((groups, 64, 4), dtype="u4")
    for i, output in enumerate(outputs):
        active = output.numpy().view("u4").reshape(groups, -1)
        result[:, :active.shape[1], i] = active
    print("random", file=stream)
    words(np.repeat(seeds, 64))
    words(result)
    print("Confirmed random", flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--manifest", type=Path, required=True)
    parser.add_argument("--lanes", type=int, default=192)
    parser.add_argument("--seed", type=int, default=2855771)
    args = parser.parse_args()
    if (wp.__version__ != "1.20.1" or sys.byteorder != "little" or not 0 <= args.seed < 2**32
            or not 192 <= args.lanes <= 1_000_000 or args.lanes % 64):
        parser.error("Use little-endian Warp 1.20.1, 192..1000000 lanes in groups of 64 and a uint32 seed")
    wp.config.enable_cpu_blocks = True
    wp.config.cache_kernels = False
    with wp.ScopedDevice("cpu"), args.output.open("x", encoding="ascii") as stream, \
            args.manifest.open("x", encoding="ascii", newline="") as manifest:
        generate(args, stream, manifest)
