"""Generate Warp 1.20.1 CPU references for one-dimensional tile writes."""

from pathlib import Path

import numpy as np
import warp as wp


@wp.kernel
def scatter(x: wp.array2d[float], source: wp.array[int], results: wp.array3d[float]):
    group = wp.tid()
    a = wp.tile_load(x[group], shape=64, storage="shared")
    reverse = wp.tile_load(source, shape=64, storage="shared")
    wp.tile_store(results[group, 0], a[reverse])
    # Warp's CPU has one lane per block. Replay the active writers in lane order.
    n = wp.min(64, 133 - group * 64)
    for i in range(n):
        wp.tile_scatter_masked(a, (i * 5 + 3) % 64, -x[group, i], i % 3 != 1)
    wp.tile_store(results[group, 1], a)
    for i in range(n):
        wp.tile_scatter_add(a, i % 4, x[group, i], i % 7 != 3)
    wp.tile_store(results[group, 2], a)


@wp.kernel
def write(x: wp.array2d[float], indices: wp.array[int], arrays: wp.array3d[float]):
    group = wp.tid()
    a = wp.tile_load(x[group], shape=64)
    idx = wp.tile_load(indices, shape=64, storage="shared")
    old = wp.tile_atomic_add(arrays[group, 0], a)
    prior = wp.tile_atomic_add_indexed(arrays[group, 1], idx, a)
    wp.tile_store_indexed(arrays[group, 2], idx, a)
    wp.tile_store(arrays[group, 3], old)
    wp.tile_store(arrays[group, 4], prior)


def generate():
    """Use exact dyadic inputs and distinct atomic destinations for deterministic old values."""
    data = np.zeros(192, dtype=np.float32)
    data[:133] = np.arange(1, 134) * 0.25
    x = wp.array(data.reshape(3, 64))
    results = wp.zeros((3, 3, 64), dtype=float)
    source = wp.array(-np.arange(1, 65, dtype=np.int32))
    wp.launch_tiled(scatter, dim=3, inputs=[x, source, results], block_dim=64)
    arrays = wp.array(np.arange(640, dtype=np.float32).reshape(2, 5, 64) - 123)
    indices = wp.array((np.arange(64, dtype=np.int32) * 7 + 5) % 64)
    wp.launch_tiled(write, dim=2, inputs=[x, indices, arrays], block_dim=64)
    return np.vstack([results.numpy().reshape(-1, 64), arrays.numpy().reshape(-1, 64)])


if __name__ == "__main__":
    if wp.__version__ != "1.20.1":
        raise RuntimeError("Expected Warp 1.20.1")
    with wp.ScopedDevice("cpu"):
        np.savetxt(Path(__file__).with_suffix(".txt"), generate(), fmt="%.9g")
