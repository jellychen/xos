"""Run typed generic scalar, vector and matrix operations through the original Warp CPU compiler."""

import argparse
from pathlib import Path
import runpy
import sys

import numpy as np
import warp as wp
from warp._src.codegen import Adjoint
from warp._src.context import builtin_functions

LAYOUT = runpy.run_path(str(Path(__file__).with_name("generic-layout.py")))
BITS, ROUND = LAYOUT["BITS"], LAYOUT["ROUND"]
FLOAT5 = wp.types.vector(length=5, dtype=wp.float32)
FLOAT23 = wp.types.matrix(shape=(2, 3), dtype=wp.float32)


def integer_program(width, scalar):
    """Resolve shaped operators normally, pin only shadowed scalar registrations."""
    dtype = scalar
    if width == 5:
        dtype = wp.types.vector(length=5, dtype=scalar)
    elif width == 6:
        dtype = wp.types.matrix(shape=(2, 3), dtype=scalar)
    ops = tuple(builtin_functions[name].overloads[8] for name in (*BITS, "bit_count"))

    @wp.kernel(module="unique", enable_backward=False)
    def run(a: wp.array[dtype], b: wp.array[dtype], base: wp.array[dtype], shift: wp.array[dtype],
            out: wp.array2d[dtype]):
        i = wp.tid()
        x = a[i]
        y = b[i]
        if wp.static(width == 1):
            out[i, 0] = wp.static(ops[0])(x, y)
            out[i, 1] = wp.static(ops[1])(x, y)
            out[i, 2] = wp.static(ops[2])(x, y)
            out[i, 3] = wp.static(ops[3])(x)
            out[i, 4] = wp.static(ops[4])(base[i], shift[i])
            out[i, 5] = wp.static(ops[5])(x, shift[i])
            out[i, 6] = scalar(wp.static(ops[6])(x))
        else:
            out[i, 0] = x & y
            out[i, 1] = x | y
            out[i, 2] = x ^ y
            out[i, 3] = ~x
            out[i, 4] = base[i] << shift[i]
            out[i, 5] = x >> shift[i]
            if wp.static(width == 5):
                out[i, 6] = x % y

    return run, dtype


def rounding_program():
    """Exercise concrete f32 calls to generic Float and Scalar bounds."""
    ops = tuple(builtin_functions[name].overloads[ordinal] for name, ordinal in ROUND)

    @wp.kernel(module="unique", enable_backward=False)
    def run(data: wp.array2d[float], out: wp.array2d[float]):
        i = wp.tid()
        x = data[i, 0]
        out[i, 0] = wp.static(ops[0])(x)
        out[i, 1] = wp.static(ops[1])(x)
        out[i, 2] = wp.static(ops[2])(x)
        out[i, 3] = wp.static(ops[3])(x)
        out[i, 4] = wp.static(ops[4])(x)
        out[i, 5] = wp.static(ops[5])(x)
        out[i, 6] = wp.static(ops[6])(x)
        out[i, 7] = wp.static(ops[7])(x)
        out[i, 8] = wp.static(ops[8])(x)
        out[i, 9] = wp.static(ops[9])(x, data[i, 1])

    return run


def classification_program():
    """Test exceptional components at every position and both values of a boolean."""
    ops = tuple(builtin_functions[name].overloads[i] for i in (4, 21) for name in LAYOUT["CLASSIFY"])

    @wp.kernel(module="unique", enable_backward=False)
    def run(data: wp.array2d[float], out: wp.array2d[int]):
        i = wp.tid()
        x = data[i, 0]
        y = data[i, 1]
        z = data[i, 2]
        w = data[i, 3]
        v = FLOAT5(x, y, z, w, data[i, 4])
        q = wp.quat(x, y, z, w)
        m = FLOAT23(x, y, z, w, data[i, 4], data[i, 5])
        out[i, 0] = int(wp.static(ops[0])(x))
        out[i, 1] = int(wp.static(ops[1])(x))
        out[i, 2] = int(wp.static(ops[2])(x))
        out[i, 3] = int(wp.isfinite(v))
        out[i, 4] = int(wp.isinf(v))
        out[i, 5] = int(wp.isnan(v))
        out[i, 6] = int(wp.static(ops[3])(q))
        out[i, 7] = int(wp.static(ops[4])(q))
        out[i, 8] = int(wp.static(ops[5])(q))
        out[i, 9] = int(wp.isfinite(m))
        out[i, 10] = int(wp.isinf(m))
        out[i, 11] = int(wp.isnan(m))
        out[i, 12] = int(not (i < 31))

    return run


def launch(index, kernel, inputs, output):
    """Bind each result column to the compiler's actual registration in call order."""
    expected = LAYOUT["selections"](index)
    tracked = {name for name, _ in expected}
    selected = []

    def capture(frame, event, op):
        if (event == "return" and frame.f_code is Adjoint.resolve_func.__code__
                and op and op.key in tracked):
            group = builtin_functions[op.key].overloads
            selected.append((op.key, next(i for i, item in enumerate(group) if item is op)))

    previous = sys.getprofile()
    try:
        sys.setprofile(capture)
        wp.load_module(module=kernel.module, device="cpu")
    finally:
        sys.setprofile(previous)
    if selected not in (expected, expected * 2):
        raise ValueError(f"Program {index} resolved {selected}, expected {expected}")
    print(f"Resolved {index} {expected}", file=sys.stderr)
    wp.launch(kernel, dim=output.shape[0], inputs=inputs, outputs=[output])
    return packed(output.numpy())


def packed(raw):
    """Zero-extend narrow patterns and split wide ones low word first."""
    if raw.dtype.itemsize < 4:
        raw = raw.view(f"<u{raw.dtype.itemsize}").astype("<u4")
    return raw.view("<u4").reshape(raw.shape[0], -1)


def sample(index, lanes, seed):
    """Prepare independent integer patterns, finite rounding cases and raw float encodings."""
    rng = np.random.default_rng([seed, index])
    if index < 6:
        width = (1, 5, 6)[index % 3]
        scalar = wp.int32 if index < 3 else wp.uint32
        kernel, dtype = integer_program(width, scalar)
        words = rng.integers(0, 2**32, (lanes, 4, width), dtype="<u4")
        a, b, base, shift = (words[:, j] for j in range(4))
        a[:8] = np.array([0, 1, 0xffffffff, 0x80000000, 0x7fffffff, 0xaaaa5555,
                          0x5555aaaa, 0x01010101], dtype="<u4")[:, None]
        b[(b == 0) | (b == 0xffffffff)] = 3
        # Keep signed left shifts defined. Right shifts retain the sign bit.
        limit = 31 if index < 3 else 32
        shift[:] = np.arange(lanes * width).reshape(lanes, width) % limit
        if index < 3:
            base[:] = 1
        shape = {1: (lanes,), 5: (lanes, 5), 6: (lanes, 2, 3)}[width]
        view = "<i4" if index < 3 else "<u4"
        inputs = [wp.array(x.reshape(shape).copy().view(view), dtype=dtype) for x in (a, b, base, shift)]
        out = wp.empty((lanes, 6 if width == 6 else 7), dtype=dtype)
    elif index < 12:
        # Vary component width and signedness without changing the registered matrix shape.
        name = LAYOUT["EXTRA"][index - 6]
        kernel, dtype = integer_program(6, getattr(wp, name))
        size = np.dtype(name).itemsize
        bits, signed = size * 8, name.startswith("int")
        full = 1 << bits
        raw = rng.integers(0, full, (lanes, 4, 2, 3), dtype=f"<u{size}")
        raw[:5, 0] = np.array([0, 1, full - 1, full // 2, full // 2 - 1],
                              dtype=raw.dtype)[:, None, None]
        raw[:, 3] = np.arange(lanes * 6).reshape(lanes, 2, 3) % (bits - signed)
        if signed:
            raw[:, 2] = 1
        inputs = [wp.array(raw[:, k].copy().view(name), dtype=dtype) for k in range(4)]
        out = wp.empty((lanes, 6), dtype=dtype)
        words = packed(raw)
    elif index == 12:
        values = rng.uniform(-512, 512, (lanes, 2)).astype("<f4")
        values[:20, 0] = [0., -0., .5, -.5, .25, -.25, 1.5, -1.5, 2.5, -2.5, 3.5, -3.5,
                          0.49999997, -0.49999997, 0.50000006, -0.50000006,
                          8388607.5, -8388607.5, 16777216., -16777216.]
        values[values[:, 1] == 0, 1] = -1.
        words = values.view("<u4")
        kernel, inputs = rounding_program(), [wp.array(values)]
        out = wp.empty((lanes, 10), dtype=wp.float32)
    else:
        words = rng.integers(0, 2**32, (lanes, 6), dtype="<u4")
        words[:48] = 0
        for k, bits in enumerate((1, 0x80000000, 0x7f800000, 0xff800000, 0x7fc43210,
                                  0xff800001, 0x7f7fffff, 0x80000001)):
            words[k * 6:k * 6 + 6] = np.eye(6, dtype="<u4") * bits
        words[48] = [0x7fc00001, 0xff800000, 0, 0, 0, 0]
        kernel, inputs = classification_program(), [wp.array(words.view("<f4"))]
        out = wp.empty((lanes, 13), dtype=wp.int32)
    actual = launch(index, kernel, inputs, out)
    return np.concatenate((words.reshape(lanes, -1), actual), axis=1)


def main():
    """Generate one reproducible program-major unsigned decimal transcript."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("path", type=Path)
    parser.add_argument("--lanes", type=int, default=LAYOUT["LANES"])
    parser.add_argument("--seed", type=int, default=LAYOUT["SEED"])
    args = parser.parse_args()
    if not 49 <= args.lanes <= 65536 or not 0 <= args.seed < 2**32:
        parser.error("Expected 49..65536 lanes and a u32 seed")
    if wp.__version__ != "1.20.1" or sys.byteorder != "little":
        raise RuntimeError("Requires little-endian Warp 1.20.1")
    wp.config.cache_kernels = False
    wp.config.quiet = True
    with wp.ScopedDevice("cpu"), args.path.open("w", encoding="ascii") as target:
        for index in range(len(LAYOUT["STRIDES"])):
            rows = sample(index, args.lanes, args.seed)
            np.savetxt(target, rows, fmt="%u")


if __name__ == "__main__":
    main()
