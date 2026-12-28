"""Generate seeded matrix factorization values and all input adjoints on Warp 1.20.1 CPU."""

import argparse
from hashlib import sha256
from pathlib import Path
import runpy
import sys

import numpy as np
import warp as wp
from warp._src.codegen import Adjoint
from warp._src.context import builtin_functions


def check_zeros(dtype):
    """Compare signed zero products for all narrow encodings to Warp's CPU instructions."""
    @wp.kernel(module="parallix_factor_zero_" + dtype.__name__)
    def multiply(y: wp.array2d[wp.uint16]):
        i = wp.tid()
        x = wp.cast(wp.uint16(i), dtype)
        a = wp.cast(wp.uint16(0), dtype)
        b = wp.cast(wp.uint16(32768), dtype)
        y[i, 0] = wp.cast(a*x, wp.uint16)
        y[i, 1] = wp.cast(x*a, wp.uint16)
        y[i, 2] = wp.cast(b*x, wp.uint16)
        y[i, 3] = wp.cast(x*b, wp.uint16)

    result = wp.empty((65536, 4), dtype=wp.uint16)
    wp.launch(multiply, 65536, outputs=[result])
    bits = np.arange(65536, dtype=np.uint16)
    inf, quiet = (0x7c00, 0x200) if dtype == wp.float16 else (0x7f80, 0x40)
    body = bits & 0x7fff
    invalid = np.where(body == inf, inf, bits) | quiet
    for j in range(4):
        sign = (bits & 0x8000) ^ (0x8000 if j >= 2 else 0)
        expected = np.where(body < inf, sign, invalid)
        if not np.array_equal(expected, result.numpy()[:, j]):
            raise ValueError(f"Unexpected {dtype.__name__} zero product, variant {j}")
    print("Confirmed", dtype.__name__, "signed zero products", result.size, flush=True)


def build(name, ordinal, bits):
    """Compile one overload and identify the actual declaration by object identity."""
    base = builtin_functions[name]
    op = base.overloads[ordinal] if ordinal == 3 else base
    n = 2 if name == "svd2" else 3
    scalar, vec2, vec3, mat2, mat3 = {
        16: (wp.float16, wp.vec2h, wp.vec3h, wp.mat22h, wp.mat33h),
        32: (wp.float32, wp.vec2f, wp.vec3f, wp.mat22f, wp.mat33f),
        64: (wp.float64, wp.vec2d, wp.vec3d, wp.mat22d, wp.mat33d),
    }[bits]
    vector, matrix = (vec2, mat2) if n == 2 else (vec3, mat3)

    @wp.kernel(module=f"parallix_factor_{name}_{ordinal}")
    def run(x: wp.array[matrix], y: wp.array2d[scalar]):
        i = wp.tid()
        a = x[i]
        if wp.static(name == "qr3"):
            if wp.static(ordinal == 4):
                q = matrix()
                r = matrix()
                wp.qr3(a, q, r)
            else:
                q, r = wp.static(op)(a)
            for j in range(3):
                for k in range(3):
                    y[i, j * 3 + k] = q[j, k]
                    y[i, 9 + j * 3 + k] = r[j, k]
        elif wp.static(name == "eig3"):
            if wp.static(ordinal == 4):
                basis = matrix()
                d = vector()
                wp.eig3(a, basis, d)
            else:
                basis, d = wp.static(op)(a)
            for j in range(3):
                y[i, 9 + j] = d[j]
                for k in range(3):
                    y[i, j * 3 + k] = basis[j, k]
        else:
            if wp.static(ordinal == 4):
                u = matrix()
                s = vector()
                v = matrix()
                wp.static(op)(a, u, s, v)
            else:
                u, s, v = wp.static(op)(a)
            for j in range(wp.static(n)):
                y[i, wp.static(n*n) + j] = s[j]
                for k in range(wp.static(n)):
                    y[i, j*n + k] = u[j, k]
                    y[i, wp.static(n*n+n) + j*n + k] = v[j, k]

    selected = set()

    def trace(frame, event, value):
        if (event == "return" and frame.f_code is Adjoint.resolve_func.__code__
                and value is not None and value.key == name):
            parent = value.generic_parent if value.generic_parent is not None else value
            selected.add(next(i for i, item in enumerate(base.overloads) if item is parent))

    previous = sys.getprofile()
    try:
        sys.setprofile(trace)
        wp.load_module(module=run.module, device="cpu")
    finally:
        sys.setprofile(previous)
    if selected != {ordinal}:
        raise ValueError(f"Expected {name}#{ordinal}, selected {selected}")
    return run, scalar, matrix


def generate(stream, rows, seed):
    """Exercise all result channels, repeated spectra, rank loss and rescaling."""
    print(rows, seed, file=stream)
    for name, ordinal, bits, n, count in layout["cases"]():
        program, scalar, matrix = build(name, ordinal, bits)
        rng = np.random.default_rng([seed, bits, ordinal, *name.encode("ascii")])
        dtype = np.dtype(f"f{bits // 8}")
        data = rng.uniform(-1.5, 1.5, size=(rows, n, n))
        if name == "eig3":
            data = (data + data.transpose(0, 2, 1)) / 2
        weights = rng.uniform(-1, 1, size=(rows, count)).astype(dtype)
        weights[16:16 + count] = np.eye(count)
        eye = np.eye(n)
        data[:9] = [eye, np.zeros_like(eye), -eye, eye[::-1], np.ones_like(eye),
                    np.diag(np.arange(n)), np.diag(np.arange(1, n + 1)), eye * 0.5, eye]
        data[8, 0, 0] = np.nextafter(dtype.type(1), dtype.type(2))
        data[9] = data[0]
        data[9, 0, 1] = -0.0
        data[10] = -np.zeros_like(eye)
        data[11] = np.zeros_like(eye)
        if name == "svd2":
            small, large = {16: (-14, 14), 32: (-64, 88), 64: (-300, 405)}[bits]
            data[12] *= 2.0**small
            data[13] *= 2.0**large
            data[14] = [[0.0, -2], [1, 0.0]]
            data[15] = [[-3, 2], [6, -4]]
        if name == "eig3":
            # One repeated spectrum with matrix cotangents, one with values only.
            weights[11, :9] = 0
            weights[12:15, :9] = 0
        data = data.astype(dtype)
        x = wp.array(data, dtype=matrix, requires_grad=True)
        y = wp.empty((rows, count), dtype=scalar, requires_grad=True)
        with wp.Tape() as tape:
            wp.launch(program, rows, inputs=[x], outputs=[y])
        tape.backward(grads={y: wp.array(weights, dtype=scalar)})
        slopes = x.grad.numpy().reshape(rows, n*n)
        result = np.column_stack((data.reshape(rows, n*n), weights, y.numpy(), slopes))
        if not np.all(np.any(np.isfinite(slopes) & (slopes != 0), axis=0)):
            raise ValueError(f"Inert gradient in {name}#{ordinal}")
        print(name, ordinal, bits, n, count, file=stream)
        words = result.view(np.uint16 if bits == 16 else np.uint32)
        np.savetxt(stream, words, fmt="%u")
        print("Confirmed", name, ordinal, bits, rows, "nonfinite", np.sum(~np.isfinite(result)), flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, default=Path(__file__).with_suffix(".txt"))
    parser.add_argument("--stress", action="store_true")
    args = parser.parse_args()
    if wp.__version__ != "1.20.1" or sys.byteorder != "little":
        raise RuntimeError("Expected little-endian Warp 1.20.1")
    if args.stress and args.output.resolve() == Path(__file__).with_suffix(".txt").resolve():
        parser.error("Use a separate --output for stress inputs")
    layout = runpy.run_path(str(Path(__file__).with_name("factor-layout.py")))
    wp.config.cache_kernels = False
    with wp.ScopedDevice("cpu"), args.output.open("w", encoding="ascii", newline="") as stream:
        check_zeros(wp.float16)
        check_zeros(wp.bfloat16)
        generate(stream, 4097 if args.stress else 73, 1910604301 if args.stress else 2801951153)
    if sha256(args.output.read_bytes()).hexdigest() != layout["STRESS" if args.stress else "FIXED"]:
        raise ValueError("Changed Warp factorization reference")
