"""Create independent shaped results and seeded gradients on NVIDIA Warp CPU."""

import argparse
import csv
import sys
from pathlib import Path
import runpy

import numpy as np
import warp as wp


layout = runpy.run_path(str(Path(__file__).with_name("shaped-layout.py")))
LANES = 37


def program(name, left, right, result, real, arity):
    """Resolve the exact typed overload and compile its reverse kernel."""

    from warp._src.context import builtin_functions

    spatial = builtin_functions["spatial_vector"]
    spatial_adjoint = builtin_functions["spatial_adjoint"]

    @wp.kernel(module="unique", enable_backward=name not in (
            "isfinite", "isinf", "isnan", "argmin", "argmax", "mod", "sign"))
    def run(a: wp.array[left], b: wp.array[right], t: wp.array[real],
            x: wp.array[real], y: wp.array[real], z: wp.array[real], out: wp.array[result]):
        i = wp.tid()
        if wp.static(name == "add"):
            out[i] = a[i] + b[i]
        elif wp.static(name == "sub"):
            out[i] = a[i] - b[i]
        elif wp.static(name == "neg"):
            out[i] = -a[i]
        elif wp.static(name == "pos"):
            out[i] = +a[i]
        elif wp.static(name == "cw_mul"):
            out[i] = wp.cw_mul(a[i], b[i])
        elif wp.static(name == "cw_div"):
            out[i] = wp.cw_div(a[i], b[i])
        elif wp.static(name == "sign"):
            out[i] = wp.sign(a[i])
        elif wp.static(name == "mod"):
            out[i] = a[i] % b[i]
        elif wp.static(name == "argmin"):
            out[i] = real(wp.argmin(a[i]))
        elif wp.static(name == "argmax"):
            out[i] = real(wp.argmax(a[i]))
        elif wp.static(name == "ddot"):
            out[i] = wp.ddot(a[i], b[i])
        elif wp.static(name == "trace"):
            out[i] = wp.trace(a[i])
        elif wp.static(name == "transpose"):
            out[i] = wp.transpose(a[i])
        elif wp.static(name == "get_diag"):
            out[i] = wp.get_diag(a[i])
        elif wp.static(name == "mul"):
            out[i] = a[i] * b[i]
        elif wp.static(name == "div"):
            out[i] = a[i] / b[i]
        elif wp.static(name == "lerp"):
            out[i] = wp.lerp(a[i], b[i], t[i])
        elif wp.static(name == "isfinite"):
            out[i] = real(wp.isfinite(a[i]))
        elif wp.static(name == "isinf"):
            out[i] = real(wp.isinf(a[i]))
        elif wp.static(name == "isnan"):
            out[i] = real(wp.isnan(a[i]))
        elif wp.static(name == "determinant"):
            out[i] = wp.determinant(a[i])
        elif wp.static(name == "inverse"):
            out[i] = wp.inverse(a[i])
        elif wp.static(name == "abs"):
            out[i] = wp.abs(a[i])
        elif wp.static(name == "cross"):
            out[i] = wp.cross(a[i], b[i])
        elif wp.static(name == "diag"):
            out[i] = wp.diag(a[i])
        elif wp.static(name == "dot"):
            out[i] = wp.dot(a[i], b[i])
        elif wp.static(name == "length"):
            out[i] = wp.length(a[i])
        elif wp.static(name == "length_sq"):
            out[i] = wp.length_sq(a[i])
        elif wp.static(name == "min" and arity == 1):
            out[i] = wp.min(a[i])
        elif wp.static(name == "min"):
            out[i] = wp.min(a[i], b[i])
        elif wp.static(name == "max" and arity == 1):
            out[i] = wp.max(a[i])
        elif wp.static(name == "max"):
            out[i] = wp.max(a[i], b[i])
        elif wp.static(name == "normalize"):
            out[i] = wp.normalize(a[i])
        elif wp.static(name == "outer"):
            out[i] = wp.outer(a[i], b[i])
        elif wp.static(name == "skew"):
            out[i] = wp.skew(a[i])
        elif wp.static(name == "spatial_vector" and arity == 0):
            out[i] = spatial()
        elif wp.static(name == "spatial_vector" and arity == 2):
            out[i] = spatial(a[i], b[i])
        elif wp.static(name == "spatial_vector"):
            out[i] = spatial(a[i], b[i], t[i], x[i], y[i], z[i])
        elif wp.static(name == "spatial_top"):
            out[i] = wp.spatial_top(a[i])
        elif wp.static(name == "spatial_bottom"):
            out[i] = wp.spatial_bottom(a[i])
        elif wp.static(name == "spatial_cross"):
            out[i] = wp.spatial_cross(a[i], b[i])
        elif wp.static(name == "spatial_cross_dual"):
            out[i] = wp.spatial_cross_dual(a[i], b[i])
        elif wp.static(name == "spatial_dot"):
            out[i] = wp.spatial_dot(a[i], b[i])
        elif wp.static(name == "spatial_adjoint"):
            out[i] = spatial_adjoint(a[i], b[i])
        elif wp.static(name == "velocity_at_point"):
            out[i] = wp.velocity_at_point(a[i], b[i])
        elif wp.static(name == "transform_twist"):
            out[i] = wp.transform_twist(a[i], b[i])
        elif wp.static(name == "transform_wrench"):
            out[i] = wp.transform_wrench(a[i], b[i])

    return run


def generate(stream, cases=layout["programs"], shapes=layout["shapes"], seed_value=180143841,
             *, lanes=LANES, append=None):
    """Use non-symmetric cotangents to expose transpose and accumulation errors."""
    rng = np.random.default_rng(seed_value)
    widths = dict(shapes())
    for label, n, name, args, result, dtype in cases():
        real = getattr(wp, dtype)
        fmt, raw = ("<f2", "<u2") if real == wp.float16 else ("<f4", "<u4")
        if real == wp.float64:
            fmt = "<f8"
        backward = result != "p" and name not in ("sign", "mod")
        types = {"m": wp.types.matrix(shape=(n, n), dtype=real),
                 "v": wp.types.vector(length=n, dtype=real), "s": real, "p": real,
                 "x": wp.types.vector(length=6, dtype=real), "t": wp.transform,
                 "h": wp.types.matrix(shape=(6, 6), dtype=real)}
        dims = {"m": (lanes, n, n), "v": (lanes, n), "s": (lanes,), "p": (lanes,),
                "x": (lanes, 6), "t": (lanes, 7), "h": (lanes, 6, 6)}
        values = []
        for k, kind in enumerate(args):
            x = rng.uniform(-1.75, 1.75, dims[kind]).astype(fmt)
            if k == 1 and name in ("div", "cw_div"):
                x[np.abs(x) < 0.25] = 0.25
            elif name in ("inverse", "determinant"):
                x += np.eye(n, dtype=fmt) * 4
                x[0] = 0
                x[1] = np.eye(n, dtype=fmt)
                x[2] = x[1, ::-1]
                x[3, -1] = 0
            elif result == "p" and kind == "v":
                x[::4, 0] = np.nan
                x[1::4, -1] = np.inf
                x[2::4, 1] = -np.inf
                x[3] = -0.
                x[4] = np.nan
            elif result == "p":
                x[::4, 0, 0] = np.nan
                x[1::4, -1, -1] = np.inf
                x[2::4, 0, 1] = -np.inf
                x[0, -1, -1] = np.inf
            else:
                x[0] = -0.
                x[1] = 0.
                x[2] = 2.**-24
                x[3] = -1.
            if real == wp.float64 and name not in ("determinant", "inverse") and result != "p":
                x[2] = np.nextafter(1., 2.) if k == 0 else np.nextafter(1., 0.)
                if k == 0:
                    x[8:9] = np.nextafter(0., 1.)
                    x[9:10] = np.finfo(fmt).tiny
                if name == "mod" and k == 1:
                    x[x == 0.] = 0.5
            if kind == "t":
                x[0, -1] = 1
                x[1, -2] = 1
                x[4:, 3:] /= np.linalg.norm(x[4:, 3:], axis=1, keepdims=True)
            if name in ("min", "max"):
                x[4, ::2] = 1
                x[4, 1::2] = -1
                x[5, 0] = np.nan if k == 0 else 1
                x[6, -1] = np.nan if k == 1 or len(args) == 1 else -1
            if name in ("length", "length_sq", "normalize"):
                x[4] = 32768 if real == wp.float16 else 2.**32
                x[5] = 2.**-14 if real == wp.float16 else 2.**-40
                x[6, 1:] = -0.
                x[7] = np.finfo(fmt).max
            values.append(wp.array(x, dtype=types[kind], requires_grad=backward))
        kernel = program(name, values[0].dtype if args else real, values[1].dtype if len(args) > 1 else real,
                         types[result], real, len(args))
        extra = wp.zeros(lanes, dtype=real)
        output = wp.empty(lanes, dtype=types[result], requires_grad=backward)
        with wp.Tape() as tape:
            wp.launch(kernel, dim=lanes, inputs=values + [extra] * (6 - len(args)), outputs=[output])
        columns = [*values]
        if backward:
            seed = wp.array(rng.uniform(-2, 2, dims[result]).astype(fmt), dtype=types[result])
            if args:
                tape.backward(grads={output: seed})
            columns.extend([seed, output, *(v.grad for v in values)])
        else:
            columns.append(output)
        words = np.column_stack([v.numpy().reshape(lanes, -1).view(raw) for v in columns])
        if words.shape[1] != sum(widths[label]):
            raise ValueError(f"Incorrect input or result layout for {label}")
        if append is None:
            np.savetxt(stream, words, fmt="%u")
        else:
            append(label, words)


def verified(stream):
    """Inspect the actual target overload selected by Warp for each individual kernel."""
    from warp._src.codegen import Adjoint
    from warp._src.context import builtin_functions

    with Path(__file__).with_name("shaped-samples.csv").open(encoding="utf-8") as source:
        rows = list(csv.DictReader(source))
    targets = {r["label"]: (r["symbol"][5:], int(r["ordinal"])) for r in rows}
    if len(targets) != len(rows) or targets.keys() != dict(layout["shapes"]()).keys():
        raise ValueError("Missing or duplicate shaped registrations")
    code = Adjoint.resolve_func.__code__
    selected = set()
    operation = None

    def record(frame, event, value):
        if event == "return" and frame.f_code is code and value is not None and value.key == operation:
            entry = builtin_functions[value.key]
            selected.add((value.key, getattr(entry, "overloads", [entry]).index(value)))

    def checked():
        nonlocal operation
        for case in layout["programs"]():
            label, _, operation, *_ = case
            selected.clear()
            yield case
            if selected != {targets[label]}:
                raise ValueError(f"{label} expected {targets[label]}, resolved {sorted(selected)}")

    profile, cache = sys.getprofile(), wp.config.cache_kernels
    try:
        wp.config.cache_kernels = False
        sys.setprofile(record)
        generate(stream, cases=checked)
    finally:
        sys.setprofile(profile)
        wp.config.cache_kernels = cache
    print(f"Confirmed {len(set(targets.values()))} registrations across {len(rows)} typed programs")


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
            verified(stream)
        else:
            generate(stream)


if __name__ == "__main__":
    main()
