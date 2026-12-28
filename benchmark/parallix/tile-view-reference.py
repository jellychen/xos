"""Build exact Warp 1.20.1 CPU examples for tile views, maps, conversions and reductions."""

from pathlib import Path

import numpy as np
import warp as wp


@wp.func
def affine(x: float):
    return 2.0 * x - 3.0


@wp.kernel
def aliases(source: wp.array2d[float], result: wp.array3d[float]):
    g = wp.tid()
    x = wp.tile_load(source[g], shape=64, storage="shared")
    original = wp.tile_reshape(x, shape=(8, -1))
    target = wp.tile_empty(shape=(1, 8, 1, 8), dtype=float, storage="shared")
    plane = wp.tile_squeeze(target, axis=(0, -2))
    wp.tile_assign(plane, original)

    window = wp.tile_view(plane, offset=(1, 2), shape=(5, 3))
    wp.tile_assign(window, wp.tile_map(affine, window))
    first = wp.tile_view(original, offset=(0, 1), shape=(1, 6))
    wp.tile_assign(plane, first, offset=(7, 2))
    wp.tile_store(result[g, 0], wp.tile_reshape(target, shape=(64,)))
    wp.tile_store(result[g, 1], wp.tile_view(plane, offset=(7,)))
    wp.tile_store(result[g, 2], wp.tile_squeeze(plane[1:7:2, 4:5]))
    wp.tile_store(result[g, 3], wp.tile_view(plane[::-1, ::-1], offset=(0,)))


@wp.kernel
def transform(source: wp.array2d[float], result: wp.array3d[float]):
    g = wp.tid()
    x = wp.tile_load(source[g], shape=64, storage="shared")
    positive = wp.tile_map(wp.abs, x)
    wp.tile_store(result[g, 4], wp.tile_map(wp.add, positive, x))
    t = wp.tile_reshape(positive, shape=(8, 8))
    integers = wp.tile_astype(t, dtype=wp.uint32)
    restored = wp.tile_astype(integers, dtype=wp.float32)
    wp.tile_store(result[g, 5], wp.tile_reshape(restored, shape=(-1,)))
    sums = wp.tile_reduce(wp.add, integers, axis=0)
    wp.tile_store(result[g, 6], wp.tile_astype(sums, dtype=wp.float32))


@wp.kernel
def reductions(source: wp.array2d[float], result: wp.array3d[float]):
    g = wp.tid()
    x = wp.tile_load(source[g], shape=64, storage="shared")
    matrix = wp.tile_reshape(x, shape=(8, 8))
    part = wp.tile_view(matrix, offset=(1, 2), shape=(5, 3))
    wp.tile_store(result[g, 7], wp.tile_reduce(wp.add, part, axis=1))
    wp.tile_store(result[g, 8], wp.tile_reduce(wp.max, part, axis=0))
    wp.tile_store(result[g, 9], wp.tile_reduce(wp.min, wp.tile_map(wp.abs, part)))
    wp.tile_store(result[g, 10], wp.tile_reduce(wp.add, part))


def generate():
    """Fill short output tails with a sentinel so padded stores are visible."""
    data = np.arange(192, dtype=np.int32).reshape(3, 64)
    data = (((data * 17 + 5) % 97) - 48.5).astype(np.float32) / 4
    x = wp.array(data)
    out = wp.array(np.full((3, 11, 64), -999, dtype=np.float32))
    for kernel in (aliases, transform, reductions):
        wp.launch_tiled(kernel, dim=3, inputs=[x, out], block_dim=64)
    expected = out.numpy().transpose(1, 0, 2).copy()
    for g in range(3):
        # Independently check the alias writes, non-unit strides and reduction axes.
        matrix = data[g].reshape(8, 8)
        updated = matrix.copy()
        updated[1:6, 2:5] = 2 * updated[1:6, 2:5] - 3
        updated[7, 2:] = matrix[0, 1:7]
        view = matrix[1:6, 2:5]
        integers = np.abs(matrix).astype(np.uint32)
        checks = [updated, updated[7], updated[1:7:2, 4], updated[-1, ::-1],
                  np.abs(matrix) + matrix, integers, integers.sum(axis=0), view.sum(axis=1),
                  view.max(axis=0), np.abs(view).min(), view.sum()]
        for j, check in enumerate(checks):
            values = np.asarray(check).ravel()
            np.testing.assert_array_equal(expected[j, g, :values.size], values)
            np.testing.assert_array_equal(expected[j, g, values.size:], -999)
    return np.vstack([data, expected.reshape(-1, 64)])


if __name__ == "__main__":
    if wp.__version__ != "1.20.1":
        raise RuntimeError("Expected Warp 1.20.1")
    with wp.ScopedDevice("cpu"):
        rows = generate()
    np.savetxt(Path(__file__).with_suffix(".txt"), rows, fmt="%.9g")
