"""Rebuild the device view reference on a CPU with warp-lang 1.20.1."""

from pathlib import Path

import numpy as np
import warp as wp


@wp.kernel
def combine(
    a: wp.array4d(dtype=wp.float32),
    b: wp.array4d(dtype=wp.float32),
    out: wp.array4d(dtype=wp.float32),
):
    i, j, k, l = wp.tid()
    offset = wp.float32(i * 1000 + j * 100 + k * 10 + l)
    out[i, j, k, l] = a[i, j, k, l] * 2.0 - b[i, j, k, l] + offset


def generate():
    if wp.__version__ != "1.20.1":
        raise RuntimeError("Expected Warp 1.20.1")
    with wp.ScopedDevice("cpu"):
        values = ((np.arange(1155) * 37 % 257 - 128) * 0.125).astype(np.float32)
        parent = wp.array(values).reshape((3, 5, -1, 11))
        backing = wp.full(shape=parent.shape, value=-7.0, dtype=wp.float32)
        a = parent[:, 1::2, ::2, 2::3].transpose((2, 0, 3, 1))
        b = parent[:, 0:4:2, ::2, 1:10:3].transpose((2, 0, 3, 1))
        out = backing[:, 1::2, ::2, 2::3].transpose((2, 0, 3, 1))
        wp.launch(combine, dim=a.shape, inputs=[a, b, out])
        if tuple(out.shape) != (4, 3, 3, 2) or out.is_contiguous:
            raise RuntimeError("Unexpected Warp layout")
        for array in (a.contiguous(), out.contiguous(), out.transpose().contiguous(), backing):
            yield from array.numpy().ravel().view(np.uint32)


if __name__ == "__main__":
    words = list(generate())
    if len(words) != 1371:
        raise RuntimeError("Unexpected reference length")
    Path(__file__).with_suffix(".txt").write_text(
        "".join(f"{int(word):08x}\n" for word in words), encoding="ascii"
    )

