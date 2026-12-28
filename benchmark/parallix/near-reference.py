"""Run Warp 1.20.1 typed expect_near calls and collect exact native stdout per program."""

import argparse
import ctypes
from pathlib import Path
import runpy
import subprocess
from tempfile import TemporaryDirectory
import sys

import numpy as np
import warp as wp
from warp._src.codegen import Adjoint
from warp._src.context import builtin_functions

HERE = Path(__file__).resolve().parent
LAYOUT = runpy.run_path(str(HERE / "near-layout.py"))
wp.config.quiet = True


def program(ordinal, shape):
    """Select generic scalar and quaternion registrations explicitly when concrete types shadow them."""
    kind, name, rows, cols = shape
    real = getattr(wp, name)
    dtype = real
    if kind == "vector":
        dtype = wp.types.vector(length=rows, dtype=real)
    elif kind == "quat":
        dtype = wp.types.quaternion(dtype=real)
    elif kind == "matrix":
        dtype = wp.types.matrix(shape=(rows, cols), dtype=real)
    op = (builtin_functions["expect_near"].overloads[ordinal] if ordinal in LAYOUT["EXPLICIT"]
          else wp.expect_near)

    @wp.kernel(module="unique", enable_backward=False)
    def run(a: wp.array[dtype], b: wp.array[dtype], limits: wp.array[real], count: int):
        wp.printf("ordinal %d\n", wp.static(ordinal))
        for j in range(count):
            wp.printf("case %d\n", j)
            wp.static(op)(a[j], b[j], limits[j])

    return run, dtype


def bind(kernel, ordinal):
    """Verify each actual compiler selection by object identity before recording a transcript."""
    hits = []

    def capture(frame, event, fn):
        if (event == "return" and frame.f_code is Adjoint.resolve_func.__code__
                and fn and fn.key == "expect_near"):
            items = builtin_functions[fn.key].overloads
            hits.append(next(i for i, obj in enumerate(items) if obj is fn))

    previous = sys.getprofile()
    try:
        sys.setprofile(capture)
        wp.load_module(module=kernel.module, device="cpu")
    finally:
        sys.setprofile(previous)
    if hits not in ([ordinal], [ordinal, ordinal]):
        raise ValueError(f"Warp selected {hits} for expected registration {ordinal}")
    print(f"Resolved expect_near:{ordinal}", file=sys.stderr, flush=True)


def data(ordinal, shape, lanes, seed):
    """Combine randomized values with exact boundaries, NaNs and precision-dependent comparisons."""
    _, name, rows, cols = shape
    n = rows * max(1, cols)
    rng = np.random.default_rng([seed, ordinal])
    values = rng.uniform(-16, 16, size=(lanes, 2*n + 1))
    a, b, limit = values[:, :n], values[:, n:-1], values[:, -1]
    limit[:] = rng.uniform(0., 30., size=lanes)
    b[:14] = 0.
    a[:14] = 0.
    limit[:14] = .5
    a[0, -1] = .5
    a[1, -1] = -.625
    limit[2] = -.125
    a[2, 0] = -0.
    a[3, 0], b[3, 0] = 1., -1.
    a[4, -1] = np.nan
    a[5, 0], b[5, 0] = np.inf, np.inf
    b[6, -1] = -np.inf
    a[7, 0], limit[7] = -4., np.nan
    a[8, -1], b[8, -1], limit[8] = 2.**-14, -(2.**-14), 2.**-14
    a[9, 0], b[9, 0], limit[9] = 1., 1. + 2.**-40, 2.**-41
    a[10, :], b[10, :], limit[10] = np.nan, -0., -1.
    a[11, 0], b[11, 0], limit[11] = 65504., -65504., 65504.
    a[12, -1], b[12, -1], limit[12] = 1.234564999, 0., 1.234564998
    a[13, 0], b[13, 0], limit[13] = 0., -0., -0.
    if n > 1:
        a[4, 0] = 2.
        b[5, -1] = 3.
    if name == "float64":
        a[8, -1], b[8, -1], limit[8] = 1.e230, 1.e-200, 1.e-210
    if name == "bfloat16":
        return (values.astype("<f4").view("<u4") >> 16).astype("<u2")
    return values.astype(name)


def packed(values, name):
    """Keep the same little-endian payloads on both sides of the comparison."""
    if name == "float64":
        return values.view("<u4")
    if name == "float32":
        return values.view("<u4")
    return values.view("<u2").astype("<u4")


def collect(args):
    """Emit delimited native stdout and write a separate binary file of kernel inputs."""
    wp.config.cache_kernels = False
    with wp.ScopedDevice("cpu"), args.output.open("xb") as file:
        for ordinal, shape in enumerate(LAYOUT["shapes"]()):
            kernel, dtype = program(ordinal, shape)
            bind(kernel, ordinal)
            _, name, rows, cols = shape
            raw = data(ordinal, shape, args.lanes, args.seed)
            packed(raw, name).tofile(file)
            n = rows * max(1, cols)

            def vector(block):
                if name == "bfloat16":
                    return wp.array(block.copy()).view(wp.bfloat16)
                return wp.array(block.copy(), dtype=dtype)

            vectors = (args.lanes, rows, cols) if cols else ((args.lanes, n) if n > 1 else (args.lanes,))
            a = vector(raw[:, :n].reshape(vectors))
            b = vector(raw[:, n:-1].reshape(vectors))
            tolerance = (vector(raw[:, -1]) if name == "bfloat16"
                         else wp.array(raw[:, -1].copy(), dtype=getattr(wp, name)))
            print(f"BEGIN {ordinal}", flush=True)
            wp.launch(kernel, 1, inputs=[a, b, tolerance, args.lanes])
            wp.synchronize()
            ctypes.CDLL(None).fflush(None)
            print(f"END {ordinal}", flush=True)


def assemble(path, stdout, stderr, lanes, seed):
    """Keep every byte between the native markers, including row separators and trailing spaces."""
    import struct
    words = memoryview(path.read_bytes())
    result = bytearray(struct.pack("<III", 0x4e523031, lanes, seed))
    offset = 0
    log = stdout.replace(b"\r\n", b"\n")
    selected = [line for line in stderr.decode().splitlines() if line.startswith("Resolved ")]
    if selected != [f"Resolved expect_near:{i}" for i in range(35)]:
        raise ValueError("Changed Warp diagnostic registrations")
    for ordinal, (_, dtype, rows, cols) in enumerate(LAYOUT["shapes"]()):
        begin, end = f"BEGIN {ordinal}\n".encode(), f"END {ordinal}\n".encode()
        if log.count(begin) != 1 or log.count(end) != 1:
            raise ValueError("Missing native output delimiters")
        _, _, rest = log.partition(begin)
        text, _, log = rest.partition(end)
        if (not text.startswith(f"ordinal {ordinal}\ncase 0\ncase 1\nError,".encode())
                or [line for line in text.splitlines() if line.startswith(b"case ")]
                != [f"case {i}".encode() for i in range(lanes)]):
            raise ValueError(f"Unexpected diagnostic order at {ordinal}")
        size = 4 * lanes * (2 * rows * max(1, cols) + 1) * (2 if dtype == "float64" else 1)
        result.extend(words[offset:offset + size])
        offset += size
        result.extend(struct.pack("<I", len(text)))
        result.extend(text)
    if offset != len(words) or log.strip():
        raise ValueError("Unexpected trailing diagnostic data")
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    parser.add_argument("--seed", type=int, default=LAYOUT["SEED"])
    parser.add_argument("--lanes", type=int, default=LAYOUT["LANES"])
    parser.add_argument("--child", action="store_true", help=argparse.SUPPRESS)
    args = parser.parse_args()
    if wp.__version__ != "1.20.1" or sys.byteorder != "little":
        parser.error("Requires little-endian Warp 1.20.1")
    if not 19 <= args.lanes <= 65 or not 0 <= args.seed < 2**32:
        parser.error("Expected 19 to 65 lanes and a u32 seed")
    if args.child:
        collect(args)
        return
    with TemporaryDirectory() as tmp:
        data = Path(tmp) / "inputs.bin"
        result = subprocess.run([sys.executable, "-I", __file__, data, "--child",
                                 "--lanes", str(args.lanes), "--seed", str(args.seed)], capture_output=True)
        sys.stderr.buffer.write(result.stderr)
        result.check_returncode()
        raw = assemble(data, result.stdout, result.stderr, args.lanes, args.seed)
        with args.output.open("xb") as stream:
            stream.write(raw)


if __name__ == "__main__":
    main()
