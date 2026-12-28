"""Capture independent inverse-trigonometric input gradients from Warp CPU."""

import argparse
from pathlib import Path

import numpy as np
import warp as wp


@wp.kernel
def angles(x: wp.array2d[wp.float32], y: wp.array[wp.float32], result: wp.array2d[wp.float32]):
    i = wp.tid()
    result[i, 0] = wp.asin(x[i, 0])
    result[i, 1] = wp.acos(x[i, 1])
    result[i, 2] = wp.atan2(x[i, 2], y[i])


def generate(path):
    """Store raw binary32 inputs, shared seed, then four independent derivatives."""
    rng = np.random.default_rng(2811305)
    count = 37
    a = rng.uniform(-1, 1, count).astype("<f4")
    b = rng.uniform(-3, 3, count).astype("<f4")
    seed = rng.uniform(-2, 2, count).astype("<f4")
    a[:15] = [-2, -1, -0., 0., 1, 2, -0.5, 0.5, 0., -0., 0., -0., np.nan, np.inf, -np.inf]
    a[15:19].view("<u4")[:] = [0x3f7fffff, 0x3f800001, 0xbf7fffff, 0xbf800001]
    b[:12] = [1, 1, 0., 0., 1, 1, -1, -1, -0., -0., -1, 1]
    x = wp.array(np.repeat(a[:, None], 3, axis=1), requires_grad=True)
    y = wp.array(b, requires_grad=True)
    output = wp.empty((count, 3), dtype=wp.float32, requires_grad=True)
    with wp.Tape() as tape:
        wp.launch(angles, dim=count, inputs=[x, y], outputs=[output])
    tape.backward(grads={output: wp.array(np.repeat(seed[:, None], 3, axis=1))})
    dx, dy = x.grad.numpy(), y.grad.numpy()
    if np.any(dx[[0, 1, 4, 5, 12, 13, 14, 16, 18], :2]) or np.any(dx[[2, 3, 8, 9], 2]):
        raise ValueError("Unexpected Warp boundary derivative")
    words = np.column_stack([a, b, seed, dx, dy]).view("<u4")
    np.savetxt(path, words, fmt="%u")


def main():
    """Refresh the pinned sample on the reference device."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, default=Path(__file__).with_suffix(".txt"))
    args = parser.parse_args()
    if wp.__version__ != "1.20.1":
        raise RuntimeError("Use warp-lang 1.20.1 for the reference")
    with wp.ScopedDevice("cpu"):
        generate(args.output)


if __name__ == "__main__":
    main()
