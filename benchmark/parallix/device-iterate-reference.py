"""Rebuild long and split logistic recurrences using Warp 1.20.1 CPU."""

from pathlib import Path

import numpy as np
import warp as wp


@wp.kernel(enable_backward=False)
def logistic(source: wp.array(dtype=float), steps: int, result: wp.array(dtype=float)):
    i = wp.tid()
    x = source[i]
    for _ in range(steps):
        x = (3.9375 * x) * (1.0 - x)
    result[i] = x


def generate():
    """Record inputs and both independently launched checkpoints without float text conversion."""
    if wp.__version__ != "1.20.1":
        raise RuntimeError("Expected Warp 1.20.1")
    with wp.ScopedDevice("cpu"):
        data = np.random.default_rng(2540983141).random(4097, dtype=np.float32)
        data[:7] = [-0.0, 0.0, 1.0, 0.5, 1 - 2**-24, 2**-24, 0.75]
        start = wp.array(data)
        middle, final, split = (wp.empty_like(start) for _ in range(3))
        wp.launch(logistic, dim=data.size, inputs=[start, 257, final])
        wp.launch(logistic, dim=data.size, inputs=[start, 103, middle])
        wp.launch(logistic, dim=data.size, inputs=[middle, 154, split])
        if not np.array_equal(final.numpy().view(np.uint32), split.numpy().view(np.uint32)):
            raise RuntimeError("Inconsistent Warp CPU loop results")
        for array in (start, middle, final):
            yield from array.numpy().view(np.uint32)


if __name__ == "__main__":
    Path(__file__).with_suffix(".txt").write_text(
        "".join(f"{int(word):08x}\n" for word in generate()), encoding="ascii"
    )
