"""Generate the CPU Warp 1.20.1 outputs for the general and tensor Dense probes."""

import argparse
from pathlib import Path

import numpy as np
import warp as wp


@wp.kernel
def dense(x: wp.array2d[float], w: wp.array2d[float], bias: wp.array[float],
          relu: bool, result: wp.array2d[float]):
    row, neuron = wp.tid()
    value = bias[neuron]
    for k in range(x.shape[1]):
        value += x[row, k] * w[neuron, k]
    if relu:
        value = wp.max(value, 0.0)
    result[row, neuron] = value


def predictions(rows, inputs, outputs, tensor):
    """Mirror updates between dispatches, including the unactivated small final pass."""
    x = ((np.arange(rows)[:, None] * (inputs + 1) + np.arange(inputs)) % 7 - 3).astype(np.float32)
    w = ((np.arange(outputs)[:, None] * (inputs + 1) + np.arange(inputs)) % 5 - 2).astype(np.float32)
    bias = (np.arange(outputs) % 3 - 1).astype(np.float32)
    result = wp.empty((rows, outputs), dtype=wp.float32)
    for step in range(3):
        if step == 1:
            x[0, 0] += 1
        if step == 2:
            w[0, 0] += 3
            bias[0] = 18
        wp.launch(dense, dim=(rows, outputs),
                  inputs=[wp.array(x), wp.array(w), wp.array(bias), tensor or step != 2],
                  outputs=[result])
        yield result.numpy().copy()


def main():
    """Store round-trip float text with one row per batch element in dispatch order."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, default=Path(__file__).with_suffix(".txt"))
    args = parser.parse_args()
    if wp.__version__ != "1.20.1":
        raise RuntimeError("Expected warp-lang 1.20.1")
    with wp.ScopedDevice("cpu"):
        blocks = list(predictions(17, 5, 3, False))
        blocks.extend(predictions(32, 256, 256, True))
    with args.output.open("w", encoding="utf-8") as out:
        for block in blocks:
            np.savetxt(out, block, fmt="%.9g")


if __name__ == "__main__":
    main()
