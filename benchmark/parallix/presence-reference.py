"""Check array presence, branch results and both branch cotangents in Warp 1.20.1."""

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
    ("absent", 1, float),
    ("empty", 2, wp.vec3),
    ("borrowed", 2, float),
    ("zeros", 3, wp.vec3),
    ("dense", 4, float),
)


def program(rank, dtype):
    """Instantiate the same test with a concrete rank and branch shape."""
    @wp.kernel(module="unique", enable_backward=True)
    def choose(arr: wp.array(dtype=float, ndim=rank), x: wp.array[dtype], y: wp.array[dtype],
               out: wp.array[dtype], flag: wp.array[int]):
        i = wp.tid()
        flag[i] = int(not arr)
        out[i] = wp.where(arr, x[i], y[i])
    return choose


def generate(args, stream, manifest):
    """Use live Warp storage, including a zero-element view with a non-null base."""
    rng = np.random.default_rng(args.seed)
    print(args.lanes, args.seed, file=stream)
    writer = csv.writer(manifest)
    writer.writerow(["program", "symbol", "ordinal", "signature", "inputs"])
    selected = set()

    def capture(frame, event, fn):
        if (event == "return" and frame.f_code is Adjoint.resolve_func.__code__ and fn
                and fn.key in ("unot", "where")):
            selected.add((fn.key, builtin_functions[fn.key].overloads.index(fn)))

    def words(*arrays):
        packed = np.concatenate([a.view("u4").reshape(args.lanes, -1) for a in arrays], axis=1)
        packed.tofile(stream, sep=" ", format="%u")
        stream.write("\n")

    base = wp.ones(4, dtype=float)
    conditions = {
        "absent": None,
        "empty": wp.zeros((0, 3), dtype=float),
        "borrowed": wp.array(ptr=base.ptr, capacity=base.capacity, shape=(2, 0), dtype=float, device="cpu"),
        "zeros": wp.zeros((2, 3, 4), dtype=float),
        "dense": wp.ones((2, 1, 3, 4), dtype=float),
    }
    for name, rank, dtype in CASES:
        arr = conditions[name]
        present = arr is not None and bool(arr.ptr)
        if present != (name not in ("absent", "empty")):
            raise ValueError(f"Unexpected storage for {name}")
        shape = (args.lanes, *getattr(dtype, "_shape_", ()))
        left, right, seed = rng.standard_normal((3, *shape), dtype="f4")
        # Preserve signed zeros, infinities and quiet NaN payloads through selection.
        bits = [0, 0x80000000, 0x7f800000, 0xff800000, 0x7fc12345, 0xffc54321]
        left.view("u4").flat[:6] = bits
        right.view("u4").flat[:6] = bits[::-1]
        x = wp.array(left, dtype=dtype, requires_grad=True)
        y = wp.array(right, dtype=dtype, requires_grad=True)
        out = wp.zeros(args.lanes, dtype=dtype, requires_grad=True)
        flag = wp.zeros(args.lanes, dtype=int)
        kernel = program(rank, dtype)
        selected.clear()
        previous = sys.getprofile()
        try:
            sys.setprofile(capture)
            with wp.Tape() as tape:
                wp.launch(kernel, dim=args.lanes, inputs=[arr, x, y], outputs=[out, flag])
        finally:
            sys.setprofile(previous)
        if selected != {("unot", 9), ("where", 9)}:
            raise ValueError(f"Unexpected overload {name} {selected}")
        tape.backward(grads={out: wp.array(seed, dtype=dtype)})
        zero = np.zeros_like(seed)
        expected = (left, seed, zero) if present else (right, zero, seed)
        actual = (out.numpy(), x.grad.numpy(), y.grad.numpy())
        if not np.all(flag.numpy() == int(not present)) or any(
                not np.array_equal(a.view("u4"), e.view("u4")) for a, e in zip(actual, expected)):
            raise ValueError(f"Incorrect Warp selection or gradient {name}")
        for key, ordinal in sorted(selected):
            fn = builtin_functions[key].overloads[ordinal]
            params = ", ".join(f"{k}={types.type_repr(v)}" for k, v in fn.input_types.items())
            writer.writerow([name, "warp." + key, ordinal, str(fn.signature), params])
        print("Confirmed", name, rank, present, sorted(selected), flush=True)
        print(name, file=stream)
        words(left, right, seed)
        words(flag.numpy(), *actual)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--manifest", type=Path, required=True)
    parser.add_argument("--lanes", type=int, default=513)
    parser.add_argument("--seed", type=int, default=937251)
    args = parser.parse_args()
    if (wp.__version__ != "1.20.1" or sys.byteorder != "little" or not 0 <= args.seed < 2**32
            or not 513 <= args.lanes <= 1_000_000):
        parser.error("Use little-endian Warp 1.20.1, 513..1000000 lanes and a uint32 seed")
    wp.config.cache_kernels = False
    with wp.ScopedDevice("cpu"), args.output.open("x", encoding="ascii") as stream, \
            args.manifest.open("x", encoding="ascii", newline="") as manifest:
        generate(args, stream, manifest)
