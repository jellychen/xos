"""Record typed vector programs from NVIDIA Warp 1.20.1, retaining every result bit."""

import argparse
from pathlib import Path
import runpy

import numpy as np
import warp as wp


WIDTHS = (2, 3, 4, 6)
LANES = 37


def program(dtype, width):
    """Compile concrete scalar-vector orientations, reductions and matrix construction."""
    half = dtype == wp.float16
    vector = wp.types.vector(length=width, dtype=dtype)
    matrix = wp.types.matrix(shape=(width, width), dtype=dtype)

    @wp.kernel(enable_backward=False)
    def run(a: wp.array[vector], b: wp.array[vector], edge: wp.array[vector],
            out: wp.array2d[vector], scalars: wp.array2d[dtype], matrices: wp.array2d[matrix]):
        i = wp.tid()
        x = a[i]
        y = b[i]
        e = edge[i]
        s = y[0]
        out[i, 0] = -x
        out[i, 1] = +x
        out[i, 2] = x * s
        out[i, 3] = s * x
        out[i, 4] = x / s
        out[i, 5] = s / y
        out[i, 6] = x % y
        scalars[i, 0] = dtype(wp.isfinite(e))
        scalars[i, 1] = dtype(wp.isinf(e))
        scalars[i, 2] = dtype(wp.isnan(e))
        if wp.static(half):
            out[i, 7] = x + y
            out[i, 8] = x - y
            out[i, 9] = wp.abs(x)
            out[i, 10] = wp.sign(x)
            out[i, 11] = wp.min(x, y)
            out[i, 12] = wp.max(x, y)
            out[i, 13] = wp.cw_mul(x, y)
            out[i, 14] = wp.cw_div(x, y)
            out[i, 15] = wp.lerp(x, y, s)
            out[i, 16] = wp.normalize(x)
            scalars[i, 3] = wp.dot(x, y)
            scalars[i, 4] = wp.length(x)
            scalars[i, 5] = wp.length_sq(x)
            scalars[i, 6] = wp.min(x)
            scalars[i, 7] = wp.max(x)
            scalars[i, 8] = dtype(wp.argmin(x))
            scalars[i, 9] = dtype(wp.argmax(x))
            matrices[i, 0] = wp.diag(x)
            matrices[i, 1] = wp.outer(x, y)
            if wp.static(width == 3):
                out[i, 17] = wp.cross(x, y)
                matrices[i, 2] = wp.skew(x)

    return run


def generate(stream):
    """Include both signs of zero and the full binary16 range in vector norms."""
    rng = np.random.default_rng(2673568719)
    programs = {(kind, w): program(getattr(wp, kind), w)
                for kind in ("float16", "float32") for w in WIDTHS}
    for (kind, width), kernel in programs.items():
        half = kind == "float16"
        dtype = getattr(wp, kind)
        vector = wp.types.vector(length=width, dtype=dtype)
        matrix = wp.types.matrix(shape=(width, width), dtype=dtype)
        x = rng.uniform(-4, 4, (LANES, width)).astype(kind)
        y = rng.uniform(0.125, 1, (LANES, width)).astype(kind)
        x[0] = 0
        x[0, 1::2] = -0.
        x[1] = np.arange(1, width + 1)
        x[2] = -1
        if half:
            x[3] = 2**-24
            x[4] = 0
            x[4, 0] = 65504
            x[5] = 1024
        edge = x.copy()
        edge[::4, 0] = np.nan
        edge[1::4, 1] = np.inf
        edge[2::4, -1] = -np.inf
        edge[0, -1] = np.inf
        inputs = [wp.array(v, dtype=vector) for v in (x, y, edge)]
        out = wp.empty((LANES, 17 + int(width == 3) if half else 7), dtype=vector)
        scalars = wp.empty((LANES, 10 if half else 3), dtype=dtype)
        matrices = wp.empty((LANES, 2 + int(width == 3)), dtype=matrix)
        wp.launch(kernel, dim=LANES, inputs=[*inputs, out, scalars, matrices])
        columns = [x, y, edge, out.numpy(), scalars.numpy()]
        if half:
            columns.append(matrices.numpy())
            if columns[4][4, 4] != 65504 or columns[4][3, 4] == 0:
                raise ValueError("Warp vector length lost the binary16 range")
        words = np.column_stack([v.reshape(LANES, -1) for v in columns])
        np.savetxt(stream, words.view("<u2" if half else "<u4"), fmt="%u")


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
            verify(generate, stream, "floatvec.", 158)
        else:
            generate(stream)


if __name__ == "__main__":
    main()
