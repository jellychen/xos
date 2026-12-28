"""Collect CPU tid prefix unpacking, static lengths and the actual Warp workgroup width."""

import argparse
from pathlib import Path
import runpy
import sys

import warp as wp
from warp._src.codegen import Adjoint
from warp._src.context import builtin_functions

LAYOUT = runpy.run_path(str(Path(__file__).with_name("launch-layout.py")))


def program(shape):
    """Flatten only the complete coordinates for storage, never the observed prefixes."""
    rank = len(shape)
    size = shape + (1,) * (4 - rank)
    sy, sz, sw = size[1:]

    @wp.kernel(module="unique", enable_backward=False)
    def run(out: wp.array2d[wp.int32]):
        t = wp.tid()
        i = t
        if wp.static(rank >= 2):
            a, b = wp.tid()
            i = a * wp.static(sy) + b
        if wp.static(rank >= 3):
            c, d, e = wp.tid()
            i = (c * wp.static(sy) + d) * wp.static(sz) + e
        if wp.static(rank == 4):
            f, g, h, k = wp.tid()
            i = ((f * wp.static(sy) + g) * wp.static(sz) + h) * wp.static(sw) + k
        out[i, 0] = t
        if wp.static(rank >= 2):
            out[i, 1] = a
            out[i, 2] = b
        if wp.static(rank >= 3):
            out[i, 3] = c
            out[i, 4] = d
            out[i, 5] = e
        if wp.static(rank == 4):
            out[i, 6] = f
            out[i, 7] = g
            out[i, 8] = h
            out[i, 9] = k
        tile = wp.tile_zeros(shape=(3, 7), dtype=float)
        q = wp.quat_identity()
        pose = wp.transform_identity()
        out[i, 10] = len(q)
        out[i, 11] = len(pose)
        out[i, 12] = len(tile)
        out[i, 13] = len((t, q, pose))
        out[i, 14] = wp.block_dim()

    return run


def record(shape, target):
    """Check actual object identities, including differing return counts of nullary tid."""
    kernel = program(shape)
    expected = ([("tid", i) for i in range(len(shape))] + [("len", i) for i in LAYOUT["LENGTHS"]]
                + [("block_dim", 0)])
    hits = []

    def capture(frame, event, fn):
        if (event == "return" and frame.f_code is Adjoint.resolve_func.__code__
                and fn and fn.key in ("tid", "len", "block_dim")):
            hits.append((fn.key, next(i for i, op in enumerate(builtin_functions[fn.key].overloads) if fn is op)))

    previous = sys.getprofile()
    try:
        sys.setprofile(capture)
        wp.load_module(module=kernel.module, device="cpu", block_dim=64)
    finally:
        sys.setprofile(previous)
    if hits not in (expected, expected * 2):
        raise ValueError(f"Unexpected selections at {shape}: {hits}")
    print(f"Resolved {shape}", *[f"{op}:{i}" for op, i in expected])
    count = LAYOUT["prod"](shape)
    out = wp.full((count, 15), -1, dtype=wp.int32)
    wp.launch(kernel, dim=shape, inputs=[out], block_dim=64)
    words = out.numpy().copy()
    if not (words[:, 14] == (64 if wp.config.enable_cpu_blocks else 1)).all():
        raise ValueError("Warp CPU block size changed")
    for row in words:
        target.write(" ".join(map(str, row)) + "\n")


def widths(target):
    """Observe the native width as data and as a divisor, including a partial final block."""
    @wp.kernel(module="unique", enable_backward=False)
    def probe(out: wp.array2d[int]):
        i = wp.tid()
        width = wp.block_dim()
        out[i, 0] = width
        out[i, 1] = i % width
        out[i, 2] = i // width

    lanes = LAYOUT["WIDTH_LANES"]
    for cooperative in (False, True):
        wp.config.enable_cpu_blocks = cooperative
        for request in (*LAYOUT["WIDTHS"], 1025):
            out = wp.full((lanes, 3), -1, dtype=wp.int32)
            try:
                wp.launch(probe, dim=lanes, outputs=[out], block_dim=request)
            except ValueError as error:
                if request != 1025 or "block_dim must be at most 1024" not in str(error):
                    raise
                if not (out.numpy() == -1).all():
                    raise ValueError("Output touched by rejected launch")
                print("Rejected", cooperative, request)
                continue
            if request == 1025:
                raise ValueError("Warp accepted an oversized block")
            selected = (256 if request <= 0 else request) if cooperative else 1
            words = out.numpy()
            for i, row in enumerate(words):
                if tuple(row) != (selected, i % selected, i // selected):
                    raise ValueError(f"Warp grouping changed at {cooperative} {request} lane {i}")
            print(int(cooperative), request, *words.ravel(), file=target)
            print("Verified", cooperative, request, selected, flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    parser.add_argument("--cpu-blocks", action="store_true", help="Enable Warp cooperative CPU blocks")
    parser.add_argument("--widths", action="store_true", help="Compare default and cooperative width resolution")
    args = parser.parse_args()
    if wp.__version__ != "1.20.1":
        parser.error("Expected Warp 1.20.1")
    wp.config.enable_cpu_blocks = args.cpu_blocks
    wp.config.cache_kernels = False
    with wp.ScopedDevice("cpu"), args.output.open("x", encoding="ascii", newline="\n") as file:
        if args.widths:
            widths(file)
            return
        for shape in LAYOUT["DOMAINS"]:
            record(shape, file)


if __name__ == "__main__":
    main()
