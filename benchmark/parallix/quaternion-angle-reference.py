"""Generate seeded rotation values and all input adjoints on Warp 1.20.1 CPU."""

import argparse
from hashlib import sha256
from pathlib import Path
import runpy
import sys

import numpy as np
import warp as wp
from warp._src.codegen import Adjoint
from warp._src.context import builtin_functions


def build(name, ordinal, bits):
    """Compile one overload and identify the actual declaration by object identity."""
    base = builtin_functions[name]
    op = base.overloads[ordinal] if ordinal == 3 else base
    scalar, vec, quat = {16: (wp.float16, wp.vec3h, wp.quath), 32: (wp.float32, wp.vec3f, wp.quatf),
                         64: (wp.float64, wp.vec3d, wp.quatd)}[bits]

    @wp.kernel(module=f"parallix_{name}_{ordinal}")
    def run(x: wp.array2d[scalar], y: wp.array2d[scalar]):
        i = wp.tid()
        if wp.static(name == "quat_to_axis_angle"):
            q = quat(x[i, 0], x[i, 1], x[i, 2], x[i, 3])
            if wp.static(ordinal == 4):
                axis = vec()
                angle = scalar(0.0)
                wp.quat_to_axis_angle(q, axis, angle)
                y[i, 0] = axis[0]
                y[i, 1] = axis[1]
                y[i, 2] = axis[2]
                y[i, 3] = angle
            else:
                direction, theta = wp.static(op)(q)
                y[i, 0] = direction[0]
                y[i, 1] = direction[1]
                y[i, 2] = direction[2]
                y[i, 3] = theta
        else:
            if wp.static(name == "quat_from_axis_angle"):
                result = wp.static(op)(vec(x[i, 0], x[i, 1], x[i, 2]), x[i, 3])
            elif wp.static(name == "quat_rpy"):
                result = wp.static(op)(x[i, 0], x[i, 1], x[i, 2])
            else:
                a = quat(x[i, 0], x[i, 1], x[i, 2], x[i, 3])
                b = quat(x[i, 4], x[i, 5], x[i, 6], x[i, 7])
                result = wp.static(op)(a, b, x[i, 8])
            for j in range(4):
                y[i, j] = result[j]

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
    return run, scalar


def arguments(name, ordinal, bits, width, rows, seed):
    """Mix uniform and nonunit data with signed-zero, antipodal and half-turn cases."""
    rng = np.random.default_rng([seed, ordinal, *name.encode("ascii")])
    dtype = np.dtype(f"float{bits}")
    data = rng.uniform(-1.0, 1.0, (rows, width))
    weights = rng.uniform(-2, 2, (rows, 4)).astype(dtype)
    weights[:4] = np.eye(4)
    if name == "quat_rpy":
        data *= 2 * np.pi
        data[:7] = [[0., -0., 0.], [np.pi, 0, 0], [0, -np.pi, 0], [0, 0, np.pi],
                    [0, np.pi / 2, 0], [-2.5, -np.pi / 2, 1.25], [1.5, -2.5, -3.5]]
    elif name == "quat_from_axis_angle":
        data[:, :3] /= np.linalg.norm(data[:, :3], axis=1, keepdims=True)
        data[:, 3] *= 2 * np.pi
        data[:8] = [[1, 0, 0, 0], [0, 1, 0, -0.0], [0, 0, 1, np.pi], [1, 0, 0, -np.pi],
                    [0, 1, 0, 1e-5], [-0., -1, 0, 2 * np.pi], [0, 0, 0, 0.25], [2, -3, 4, -2.5]]
    else:
        for start in range(0, width - 3, 4):
            q = data[:, start:start + 4]
            q /= np.linalg.norm(q, axis=1, keepdims=True)
            q[::11] *= 1.5
        corners = [[0, 0, 0, 1], [-0., 0, 0, -1], [1, 0, 0, 0], [0, -1, 0, -0.],
                   [0, 0, -1, 1e-5], [0, 0, -1, -1e-5], [0, 0, 0, 0],
                   [0.5, -0.5, 0.5, -0.5], [0.125, 0, 0, 1], [0.5, 1, -0.25, 2]]
        data[:len(corners), :4] = corners
        if name == "quat_slerp":
            data[:, 8] = rng.uniform(-0.5, 1.5, rows)
            data[:10, 4:8] = [corners[i] for i in (1, 1, 3, 4, 0, 0, 2, 7, 0, 2)]
            data[:10, 8] = [0.5, 0, 1, 0.25, 0.5, 0.5, 0.25, 0.75, 0.125, -0.25]
            data[10:14, :4] = corners[0]
            data[10:14, 4:8] = [[0.03125, 0, 0, 0.9995], [-0.03125, 0, 0, -0.9995],
                                [0, 1, 0, -0.], [0, 1, 0, 0.]]
            data[10:14, 8] = 0.625
    return data.astype(dtype), weights


def generate(stream, rows, seed):
    """Store signed zeros, both double words and all derivatives without decimal conversion."""
    print(rows, seed, file=stream)
    for name, ordinal, bits, width in layout["cases"]():
        program, scalar = build(name, ordinal, bits)
        data, weights = arguments(name, ordinal, bits, width, rows, seed)
        x = wp.array(data, dtype=scalar, requires_grad=True)
        y = wp.empty((rows, 4), dtype=scalar, requires_grad=True)
        with wp.Tape() as tape:
            wp.launch(program, rows, inputs=[x], outputs=[y])
        tape.backward(grads={y: wp.array(weights, dtype=scalar)})
        result = np.column_stack((data, weights, y.numpy(), x.grad.numpy()))
        if not np.all(np.any(np.isfinite(x.grad.numpy()) & (x.grad.numpy() != 0), axis=0)):
            raise ValueError(f"Inert gradient in {name}#{ordinal}")
        print(name, ordinal, bits, width, file=stream)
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
    layout = runpy.run_path(str(Path(__file__).with_name("quaternion-angle-layout.py")))
    wp.config.cache_kernels = False
    with wp.ScopedDevice("cpu"), args.output.open("w", encoding="ascii", newline="") as stream:
        generate(stream, 4097 if args.stress else 67, 3085319759 if args.stress else 2143760951)
    if sha256(args.output.read_bytes()).hexdigest() != layout["STRESS" if args.stress else "FIXED"]:
        raise ValueError("Unexpected Warp rotations or input gradients")
