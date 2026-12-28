"""Observe Warp's type-only constructors under independent and joint output seeding."""

import argparse
from pathlib import Path
import sys

import numpy as np
import warp as wp
from warp._src.codegen import Adjoint
from warp._src.context import builtin_functions


def program(name, target):
    """Leave the scalar input disconnected from the constructor, with a live control path."""
    op = builtin_functions[name]

    @wp.kernel(module="unique", enable_backward=True)
    def run(x: wp.array[float], constant: wp.array[target], square: wp.array[float]):
        i = wp.tid()
        constant[i] = wp.static(op)(dtype=wp.float32)
        square[i] = x[i] * x[i]

    return run


def sample(name, target, width, lanes):
    """Trace the selected generic overload and verify actual adjoint writes on both passes."""
    op = builtin_functions[name]
    resolved = []
    resolve = Adjoint.resolve_func.__code__

    def trace(frame, event, fn):
        if event == "return" and frame.f_code is resolve and fn is not None and fn.key == name:
            resolved.append(fn.generic_parent if fn.generic_parent is not None else fn)

    kernel = program(name, target)
    previous = sys.getprofile()
    try:
        sys.setprofile(trace)
        wp.load_module(module=kernel.module, device="cpu")
    finally:
        sys.setprofile(previous)
    if not resolved or any(fn is not op.overloads[0] for fn in resolved):
        raise ValueError(f"Unexpected {name} overload")
    rng = np.random.default_rng(3711 + width)
    data = rng.uniform(-2, 2, (lanes, width + 2)).astype(np.float32)
    data[:3, :] = np.array([1, -1, 0], dtype=np.float32)[:, None]
    x = wp.array(data[:, 0].copy(), requires_grad=True)
    constant = wp.empty(lanes, dtype=target, requires_grad=True)
    square = wp.empty_like(x, requires_grad=True)
    columns = [data]
    for joint in (False, True):
        x.grad.zero_()
        weights = wp.array(data[:, 1:-1].copy(), dtype=target)
        control = wp.array(data[:, -1].copy()) if joint else wp.zeros_like(x)
        with wp.Tape() as tape:
            wp.launch(kernel, dim=lanes, inputs=[x], outputs=[constant, square])
        tape.backward(grads={constant: weights, square: control})
        if len(tape.gradients) != 3 or np.any(constant.grad.numpy()) or np.any(square.grad.numpy()):
            raise ValueError("Warp did not consume the seeded output adjoints")
        if joint == bool(np.all(x.grad.numpy() == 0)):
            raise ValueError("Unexpected disconnected or control gradient")
        if not joint:
            columns.extend([constant.numpy().copy(), square.numpy().copy()])
        columns.append(x.grad.numpy().copy())
    return np.column_stack(columns).view("<u4")


def main():
    """Write complete input and observed output words in program order."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--lanes", type=int, default=37)
    args = parser.parse_args()
    if wp.__version__ != "1.20.1" or not 4 <= args.lanes <= 65536:
        raise ValueError("Expected Warp 1.20.1 and 4 to 65536 lanes")
    wp.config.cache_kernels = False
    wp.init()
    wp.set_device("cpu")
    with args.output.open("w", encoding="ascii") as stream:
        for name, target, width in (("quaternion", wp.quatf, 4), ("spatial_vector", wp.spatial_vectorf, 6)):
            words = sample(name, target, width, args.lanes)
            print(name, args.lanes, file=stream)
            np.savetxt(stream, words, fmt="%u")
            print(f"Verified {name} #0, {args.lanes} lanes, two seeded Warp Tape passes")


if __name__ == "__main__":
    main()
