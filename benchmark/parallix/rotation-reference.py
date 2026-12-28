"""Generate Warp 1.20.1 CPU values and full Tape adjoints for typed rotation helpers."""

import argparse
from hashlib import sha256
from pathlib import Path
import runpy
import sys

import numpy as np
import warp as wp
from warp._src.codegen import Adjoint
from warp._src.context import builtin_functions


def build(name, bits):
    """Trace the actual user overload, including matrix precisions outside the builtin list."""
    scalar = {16: wp.float16, 32: wp.float32, 64: wp.float64}[bits]
    matrix = {16: wp.mat44h, 32: wp.mat44f, 64: wp.mat44d}[bits]
    op = getattr(wp, name)
    if op is not builtin_functions[name]:
        raise ValueError(f"Unexpected Warp function {name}")
    selected = next(f for f in op.user_overloads.values()
                    if name != "transform_decompose" or (f.input_types["m"]._shape_ == (4, 4)
                        and f.input_types["m"]._wp_scalar_type_ is scalar))

    @wp.kernel(module=f"parallix_rotation_{name}_{bits}")
    def kernel(x: wp.array2d[scalar], axes: wp.array2d[wp.int32], y: wp.array2d[scalar]):
        i = wp.tid()
        if wp.static(name == "transform_decompose"):
            m = matrix(x[i, 0], x[i, 1], x[i, 2], x[i, 3],
                       x[i, 4], x[i, 5], x[i, 6], x[i, 7],
                       x[i, 8], x[i, 9], x[i, 10], x[i, 11],
                       x[i, 12], x[i, 13], x[i, 14], x[i, 15])
            p, r, s = wp.transform_decompose(m)
            for j in range(3):
                y[i, j] = p[j]
                y[i, j + 7] = s[j]
            for j in range(4):
                y[i, j + 3] = r[j]
        elif wp.static(name == "quat_from_euler"):
            e = wp.vec3(x[i, 0], x[i, 1], x[i, 2])
            r0 = wp.quat_from_euler(e, axes[i, 0], axes[i, 1], axes[i, 2])
            for j in range(4):
                y[i, j] = r0[j]
        elif wp.static(name == "quat_to_euler" or name == "quat_to_rpy"):
            q = wp.quat(x[i, 0], x[i, 1], x[i, 2], x[i, 3])
            if wp.static(name == "quat_to_euler"):
                angles = wp.quat_to_euler(q, axes[i, 0], axes[i, 1], axes[i, 2])
            else:
                angles = wp.quat_to_rpy(q)
            for j in range(3):
                y[i, j] = angles[j]
        else:
            axis = wp.vec3(x[i, 0], x[i, 1], x[i, 2])
            spin = wp.quat(x[i, 3], x[i, 4], x[i, 5], x[i, 6])
            if wp.static(name == "quat_twist"):
                twist = wp.quat_twist(axis, spin)
                for j in range(4):
                    y[i, j] = twist[j]
            else:
                y[i, 0] = wp.static(op)(axis, spin)

    found = set()

    def trace(frame, event, result):
        if (event == "return" and frame.f_code is Adjoint.resolve_func.__code__
                and result is not None and result.key == name):
            found.add(result)

    previous = sys.getprofile()
    try:
        sys.setprofile(trace)
        wp.load_module(module=kernel.module, device="cpu")
    finally:
        sys.setprofile(previous)
    if found != {selected}:
        raise ValueError(f"Unconfirmed Warp call {name} {bits}, observed {found}")
    return kernel, scalar


def arguments(name, width, count, lanes, rng):
    """Interleave all twelve axis orders with repeated axes, poles, reflections and zero scales."""
    orders = [(i, j, k) for i in range(3) for j in range(3) for k in range(3) if i != j and j != k]
    axes = np.tile(np.array(orders, dtype="i4"), (lanes // len(orders), 1))
    x = rng.uniform(-1, 1, (lanes, width))
    weights = rng.uniform(-2, 2, (lanes, count))
    weights[:count] = np.eye(count)
    if name == "transform_decompose":
        m = x.reshape(-1, 4, 4)
        m[:, :3, :3] *= 3.0
        m[:, 3] = [0, 0, 0, 1]
        m[:8] = np.eye(4)
        m[1, :3, :3] = np.diag([0, 2, 3])
        m[2, :3, :3] = np.diag([-1, 0, 3])
        m[3, :3, :3] = np.diag([0, 0, 0])
        m[4, :3, :3] = np.diag([-1, -1, -1])
        m[5, :3, :3] = [[0, -1, 0], [1, 0, 0], [0, 0, 2]]
        m[6, :3, :3] = [[1, -2, 1], [0, 1, 1], [0, 0, -1]]
        m[7, :3, :3] = np.diag([-1, 2, -3])
        m[7, 3] = [2, 3, 4, -1]
        weights[1:4] = rng.uniform(-2, 2, (3, count))
    elif name == "quat_from_euler":
        x *= 2 * np.pi
        x[:12] = [0., -0., 0.]
        x[12:24] = [np.pi, -np.pi, np.pi / 2]
        x[24:36] = [-0.25, -1.75, 2.25]
    else:
        q = x[:, -4:]
        q /= np.linalg.norm(q, axis=1, keepdims=True)
        q[::7] *= 1.5
        if width == 7:
            x[:, :3] /= np.linalg.norm(x[:, :3], axis=1, keepdims=True)
            x[:9, :3] = [1, 0, 0]
            x[8, :3] = [0, 0, 0]
        q[:9] = [[0, 0, 0, 1], [0, -0., 0, -1], [0, 1, 0, 0], [0, 0, 1, -0.],
                 [-1, 0, 0, 0], [0.5, -0.5, 0.5, 0.5], [-0.5, 0.5, -0.5, -0.5],
                 [-0.125, 0, 0, -0.5], [0, 0, 0, 0]]
        if name == "quat_to_euler":
            q[12:24] = [0, 0, 0, 1]
            for i, (first, middle, last) in enumerate(orders):
                q[24+i] = [0, 0, 0, 0]
                q[24+i, middle] = 1.
                q[36+i] = [0, 0, 0, 0.5]
                q[36+i, middle] = 0.5 if first != last else 0
    return x, axes, weights


def generate(stream, lanes, seed):
    """Write the exact encodings, keeping integer indices and their adjoints as full words."""
    print(lanes, seed, file=stream)
    for name, bits, width, indices, count in layout["cases"]():
        kernel, scalar = build(name, bits)
        rng = np.random.default_rng([seed, bits, *name.encode("ascii")])
        data, order, weights = arguments(name, width, count, lanes, rng)
        x = wp.array(data, dtype=scalar, requires_grad=True)
        axes = wp.array(order, dtype=wp.int32, requires_grad=True)
        y = wp.empty((lanes, count), dtype=scalar, requires_grad=True)
        g = wp.array(weights, dtype=scalar)
        with wp.Tape() as tape:
            wp.launch(kernel, lanes, inputs=[x, axes], outputs=[y])
        tape.backward(grads={y: g})
        unsigned = np.uint16 if bits == 16 else np.uint32
        inputs = np.column_stack((x.numpy(), g.numpy())).view(unsigned)
        output = np.column_stack((y.numpy(), x.grad.numpy())).view(unsigned)
        raw = np.column_stack((inputs, order[:, :indices].view(np.uint32), output,
                               axes.grad.numpy()[:, :indices].view(np.uint32)))
        if not np.any(x.grad.numpy()) or np.any(axes.grad.numpy()):
            raise ValueError(f"Unexpected gradient structure in {name}")
        print(name, bits, width, indices, count, file=stream)
        np.savetxt(stream, raw, fmt="%u")
        print("Confirmed", name, bits, lanes, "nonfinite", np.sum(~np.isfinite(x.grad.numpy())), flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, default=Path(__file__).with_suffix(".txt"))
    parser.add_argument("--stress", action="store_true")
    args = parser.parse_args()
    if wp.__version__ != "1.20.1" or sys.byteorder != "little":
        raise RuntimeError("Expected little-endian Warp 1.20.1")
    if args.stress and args.output.resolve() == Path(__file__).with_suffix(".txt").resolve():
        parser.error("Use a separate --output for stress inputs")
    layout = runpy.run_path(str(Path(__file__).with_name("rotation-layout.py")))
    wp.config.cache_kernels = False
    with wp.ScopedDevice("cpu"), args.output.open("w", encoding="ascii", newline="") as stream:
        generate(stream, 6144 if args.stress else 96, 3073836711 if args.stress else 1103515245)
    if sha256(args.output.read_bytes()).hexdigest() != layout["STRESS" if args.stress else "FIXED"]:
        raise ValueError("Warp inputs or results differ from the pinned reference")
