"""Run all concrete 2, 3 and 4 component Warp integer vector registrations on CPU."""

import argparse
from pathlib import Path
import runpy

import numpy as np
import warp as wp


TYPES = ("int8", "uint8", "int16", "uint16", "int32", "uint32", "int64", "uint64")
WIDTHS = (2, 3, 4)
LANES = 37
VECTORS = 21
SCALARS = 6


def program(name, width):
    """Specialize the actual Warp operand types before invoking the registered operators."""
    dtype = getattr(wp, name)
    vector = wp.types.vector(length=width, dtype=dtype)

    @wp.kernel(enable_backward=False)
    def run(a: wp.array(dtype=vector), b: wp.array(dtype=vector),
            p: wp.array(dtype=vector), q: wp.array(dtype=vector), shift: wp.array(dtype=vector),
            out: wp.array2d(dtype=vector), reduced: wp.array2d[dtype]):
        i = wp.tid()
        x = a[i]
        y = b[i]
        s = y[0]
        u = p[i]
        v = q[i]
        out[i, 0] = x + y
        out[i, 1] = x - y
        out[i, 2] = -x
        out[i, 3] = +x
        out[i, 4] = wp.abs(x)
        out[i, 5] = wp.sign(u)
        out[i, 6] = wp.min(u, v)
        out[i, 7] = wp.max(u, v)
        out[i, 8] = wp.cw_mul(x, y)
        out[i, 9] = wp.cw_div(x, y)
        out[i, 10] = x * s
        out[i, 11] = s * x
        out[i, 12] = x / s
        out[i, 13] = s / y
        out[i, 14] = x % y
        out[i, 15] = u & v
        out[i, 16] = u | v
        out[i, 17] = u ^ v
        out[i, 18] = ~u
        out[i, 19] = vector(dtype(1)) << shift[i]
        out[i, 20] = u >> shift[i]
        if wp.static(width == 3):
            out[i, 21] = wp.cross(x, y)
        reduced[i, 0] = wp.dot(x, y)
        reduced[i, 1] = wp.length_sq(x)
        reduced[i, 2] = wp.min(u)
        reduced[i, 3] = wp.max(u)
        reduced[i, 4] = dtype(wp.argmin(u))
        reduced[i, 5] = dtype(wp.argmax(u))

    return run


def words(array, name):
    """Keep both halves of 64-bit results and clear unused bits on narrower types."""
    unsigned = np.dtype(name).newbyteorder("<")
    packed = array.astype(unsigned, copy=False).view("<u" + str(unsigned.itemsize))
    if unsigned.itemsize < 4:
        packed = packed.astype("<u4")
    return packed.reshape(LANES, -1).view("<u4")


def generate(stream):
    """Include full bit patterns, ties, both scalar orientations and bounded signed arithmetic."""
    rng = np.random.default_rng(1097547341)
    programs = {(name, width): program(name, width) for name in TYPES for width in WIDTHS}
    for (name, width), kernel in programs.items():
        dtype = getattr(wp, name)
        vector = wp.types.vector(length=width, dtype=dtype)
        shape = (LANES, width)
        bits = np.dtype(name).itemsize * 8
        signed = name.startswith("int")
        a = rng.integers(-5 if signed else 0, 6, shape, dtype=name)
        b = rng.integers(-5 if signed else 1, 6, shape, dtype=name)
        b[b == 0] = 1
        a[0] = np.arange(1, width + 1)
        b[0] = np.arange(4, 4 + width)
        a[1] = 0
        p, q = (np.frombuffer(rng.bytes(LANES * width * bits // 8), dtype=name).copy().reshape(shape)
                for _ in range(2))
        p[0] = 0
        p[1] = np.iinfo(name).max
        p[2, ::2] = np.iinfo(name).min
        p[2, 1::2] = np.iinfo(name).max
        q[2] = p[2, ::-1]
        shift = rng.integers(0, bits - int(signed), size=shape, dtype=name)
        shift[0] = 0
        shift[1] = bits - 1 - int(signed)
        args = [a, b, p, q, shift]
        out = wp.empty((LANES, VECTORS + int(width == 3)), dtype=vector)
        reduced = wp.empty((LANES, SCALARS), dtype=dtype)
        inputs = [wp.array(x, dtype=vector) for x in args]
        wp.launch(kernel, dim=LANES, inputs=[*inputs, out, reduced])
        if width == 3 and reduced.numpy()[0, 0] != 32:
            raise ValueError("Unexpected dot product")
        columns = [words(array, name) for array in [*args, out.numpy(), reduced.numpy()]]
        np.savetxt(stream, np.column_stack(columns), fmt="%u")


def main():
    """Write a pinned sample or a temporary copy for comparison."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, default=Path(__file__).with_suffix(".txt"))
    parser.add_argument("--check-overloads", action="store_true",
                        help="Trace compiler overload selection for the fixed samples")
    args = parser.parse_args()
    if wp.__version__ != "1.20.1":
        raise RuntimeError("Use warp-lang 1.20.1 for the reference")
    with wp.ScopedDevice("cpu"), args.output.open("w", encoding="ascii") as stream:
        if args.check_overloads:
            verify = runpy.run_path(str(Path(__file__).with_name("registration-check.py")))["verify"]
            verify(generate, stream, ("vec2.", "vec3.", "vec4."), 656)
        else:
            generate(stream)


if __name__ == "__main__":
    main()
