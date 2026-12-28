"""Generate 8x8 cooperative factorization and solve results with Warp 1.20.1 on CPU."""

from pathlib import Path

import numpy as np
import warp as wp


@wp.kernel
def factor_and_solve(data: wp.array4d[float], results: wp.array4d[float]):
    group = wp.tid()
    lower = wp.tile_load(data[group, 0], shape=(8, 8), storage="shared")
    upper = wp.tile_load(data[group, 1], shape=(8, 8), storage="shared")
    a = wp.tile_load(data[group, 2], shape=(8, 8), storage="shared")
    b = wp.tile_load(data[group, 3], shape=(8, 8), storage="shared")
    rhs = wp.tile_load(data[group, 4], shape=(8, 8), storage="shared")
    wp.tile_store(results[group, 0], wp.tile_cholesky(a))
    wp.tile_cholesky_inplace(b, fill_mode="upper")
    wp.tile_store(results[group, 1], b)
    wp.tile_store(results[group, 2], wp.tile_cholesky_solve(lower, rhs))
    y = wp.tile_load(data[group, 4], shape=(8, 8), storage="shared")
    wp.tile_cholesky_solve_inplace(upper, y, fill_mode="upper")
    wp.tile_store(results[group, 3], y)
    wp.tile_store(results[group, 4], wp.tile_lower_solve(lower, rhs))
    z = wp.tile_load(data[group, 4], shape=(8, 8), storage="shared")
    wp.tile_lower_solve_inplace(lower, z)
    wp.tile_store(results[group, 5], z)
    wp.tile_store(results[group, 6], wp.tile_upper_solve(upper, rhs))
    x = wp.tile_load(data[group, 4], shape=(8, 8), storage="shared")
    wp.tile_upper_solve_inplace(upper, x)
    wp.tile_store(results[group, 7], x)


def generate():
    """Poison each unused triangle and choose dyadic data for exact comparisons."""
    i, j = np.indices((8, 8))
    inputs = []
    for group in range(2):
        lower = np.tril((3 * i + 4 * j + group) % 5 - 2, -1).astype(np.float32)
        np.fill_diagonal(lower, 1 + (np.arange(8) + group) % 2)
        a = lower @ lower.T
        rhs = ((7 * i + 3 * j + 5 * group) % 17 - 8).astype(np.float32)
        inputs.append([
            np.where(i < j, -81, lower), np.where(i > j, 95, lower.T),
            np.where(i < j, 71, a), np.where(i > j, -63, a), rhs,
        ])
    data = np.asarray(inputs, dtype=np.float32)
    out = wp.zeros((2, 8, 8, 8), dtype=float)
    wp.launch_tiled(factor_and_solve, dim=2, inputs=[wp.array(data), out], block_dim=64)
    results = out.numpy()
    for source, expected in zip(data, results, strict=True):
        lower = np.tril(source[0])
        rhs = source[4]
        np.testing.assert_array_equal(expected[0], lower)
        np.testing.assert_array_equal(expected[1], lower.T)
        for offset, matrix in ((2, lower @ lower.T), (4, lower), (6, lower.T)):
            np.testing.assert_array_equal(expected[offset], expected[offset + 1])
            np.testing.assert_array_equal(np.einsum("ik,kj->ij", matrix, expected[offset]), rhs)
    return np.concatenate([data, results], axis=1).transpose(1, 0, 2, 3).reshape(-1, 8)


if __name__ == "__main__":
    if wp.__version__ != "1.20.1":
        raise RuntimeError("Expected Warp 1.20.1")
    with wp.ScopedDevice("cpu"):
        rows = generate()
    np.savetxt(Path(__file__).with_suffix(".txt"), rows, fmt="%.9g")
