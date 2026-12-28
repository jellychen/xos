"""Define the ordered matrix, vector and spatial oracle programs and their word layouts."""

import runpy
from pathlib import Path


MATRICES = runpy.run_path(str(Path(__file__).with_name("matrix-half-layout.py")))["programs"]
VECTORS = (
    ("abs", "v", "v"), ("add", "vv", "v"), ("cw_div", "vv", "v"), ("cw_mul", "vv", "v"),
    ("diag", "v", "m"), ("div", "sv", "v"), ("div", "vs", "v"), ("dot", "vv", "s"),
    ("length", "v", "s"), ("length_sq", "v", "s"), ("lerp", "vvs", "v"),
    ("max", "v", "s"), ("max", "vv", "v"), ("min", "v", "s"), ("min", "vv", "v"),
    ("mul", "sv", "v"), ("mul", "vs", "v"), ("neg", "v", "v"), ("normalize", "v", "v"),
    ("outer", "vv", "m"), ("pos", "v", "v"), ("sub", "vv", "v"),
    ("cross", "vv", "v"), ("skew", "v", "m"),
)
# v and m have order 3 here. x is a six-vector, h a spatial matrix and t a rigid transform.
SPATIAL = (
    ("spatial_vector", "vv", "x"), ("spatial_vector", "ssssss", "x"),
    ("spatial_top", "x", "v"), ("spatial_bottom", "x", "v"), ("spatial_dot", "xx", "s"),
    ("spatial_cross", "xx", "x"), ("spatial_cross_dual", "xx", "x"),
    ("spatial_adjoint", "mm", "h"), ("velocity_at_point", "xv", "v"),
    ("transform_twist", "tx", "x"), ("transform_wrench", "tx", "x"),
)


def doubles():
    """Include binary64 square matrices, vectors and spatial algebra with typed inputs."""
    for label, n, name, args, result in MATRICES():
        yield label.replace("halfmat.", "doublemat."), n, name, args, result, "float64"
    probes = (("isfinite", "v", "p"), ("isinf", "v", "p"), ("isnan", "v", "p"),
              ("argmin", "v", "p"), ("argmax", "v", "p"), ("mod", "vv", "v"), ("sign", "v", "v"))
    for n in (2, 3, 4, 6):
        for name, args, result in VECTORS + probes:
            if n == 3 or name not in ("cross", "skew"):
                yield f"vectorgrad.float64.{n}.{name}.{args}", n, name, args, result, "float64"
    for name, args, result in SPATIAL:
        if name.startswith("spatial_"):
            yield f"spatial.float64.{name}.{args}", 3, name, args, result, "float64"


def programs():
    """Enumerate typed signatures in the same order as the C++ runner."""
    for label, n, name, args, result in MATRICES():
        yield label.replace("halfmat.", "floatmat."), n, name, args, result, "float32"
    for dtype in ("float16", "float32"):
        for n in (2, 3, 4, 6):
            for name, args, result in VECTORS:
                if n == 3 or name not in ("cross", "skew"):
                    yield f"vectorgrad.{dtype}.{n}.{name}.{args}", n, name, args, result, dtype
        for name, args, result in SPATIAL:
            if dtype == "float32" or name.startswith("spatial_"):
                yield f"spatial.{dtype}.{name}.{args}", 3, name, args, result, dtype
    yield "spatial.float32.spatial_vector.zero", 3, "spatial_vector", "", "x", "float32"
    yield from doubles()


def shapes():
    """Expose forward and input-gradient columns separately to the log auditor."""
    for label, n, name, args, result, dtype in programs():
        size = {"m": n * n, "v": n, "s": 1, "p": 1, "x": 6, "h": 36, "t": 7}
        words = 2 if dtype == "float64" else 1
        inputs = words * sum(size[a] for a in args)
        width = words * size[result]
        forward = result == "p" or name in ("mod", "sign")
        yield label, (inputs, width, 0) if forward else (inputs + width, width, inputs)
