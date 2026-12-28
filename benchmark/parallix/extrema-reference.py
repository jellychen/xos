"""Record float32 min, max and both operand derivatives as raw Warp CPU words."""

import argparse
from pathlib import Path

import numpy as np
import warp as wp


@wp.kernel
def extremes(a: wp.array[float], b: wp.array[float], output: wp.array2d[float]):
    """Keep both binary operators in one kernel with separate backward seeds."""
    i = wp.tid()
    output[i, 0] = wp.min(a[i], b[i])
    output[i, 1] = wp.max(a[i], b[i])


def generate():
    """Exercise both orders of signed zero, infinities, quiet NaNs and tiny inputs."""
    words = (0, 0x80000000, 0x3F800000, 0xBF800000, 0x7F800000, 0xFF800000,
             0x7FC00123, 0xFFC00456, 1, 0x80000001, 0x00800000, 0x80800000)
    pairs = np.array([(a, b) for a in words for b in words], dtype=np.uint32)
    sources = [wp.array(column.copy().view(np.float32), dtype=wp.float32, requires_grad=True)
               for column in pairs.T]
    result = wp.zeros((len(pairs), 2), dtype=wp.float32, requires_grad=True)
    with wp.Tape() as tape:
        wp.launch(extremes, dim=len(pairs), inputs=sources, outputs=[result])
    columns = [pairs, result.numpy().view(np.uint32)]
    for index in range(2):
        tape.zero()
        seed = np.zeros((len(pairs), 2), dtype=np.float32)
        seed[:, index] = 1
        tape.backward(grads={result: wp.array(seed, dtype=wp.float32)})
        columns.extend(v.grad.numpy().copy().view(np.uint32) for v in sources)
    return np.column_stack(columns)


def main():
    """Write one input pair, two extrema and four gradients per line."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, default=Path(__file__).with_suffix(".txt"))
    args = parser.parse_args()
    if wp.__version__ != "1.20.1":
        raise RuntimeError("Use warp-lang 1.20.1 for the reference")
    with wp.ScopedDevice("cpu"):
        np.savetxt(args.output, generate(), fmt="%u")


if __name__ == "__main__":
    main()
