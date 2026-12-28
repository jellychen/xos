"""Generate exact-integer f32 tile cases with NVIDIA Warp 1.20.1 on CPU."""

from pathlib import Path

import numpy as np
import warp as wp


@wp.kernel
def probes(
    x: wp.array2d[float],
    y: wp.array2d[float],
    matrices: wp.array3d[float],
    other: wp.array3d[float],
    reverse: wp.array[int],
    out: wp.array3d[float],
    products: wp.array4d[float],
):
    group = wp.tid()
    a = wp.tile_load(x[group], shape=64)
    b = wp.tile_load(y[group], shape=64)
    wp.tile_store(out[group, 0], wp.tile_scan_inclusive(a))
    wp.tile_store(out[group, 1], wp.tile_scan_exclusive(a))
    wp.tile_store(out[group, 2], wp.tile_scan_min_inclusive(a))
    wp.tile_store(out[group, 3], wp.tile_scan_max_inclusive(a))
    wp.tile_store(out[group, 4], wp.tile_broadcast(wp.tile_sum(a), shape=(64,)))
    wp.tile_store(out[group, 5], wp.tile_broadcast(wp.tile_min(a), shape=(64,)))
    wp.tile_store(out[group, 6], wp.tile_broadcast(wp.tile_max(a), shape=(64,)))
    wp.tile_store(out[group, 7], wp.tile_full(shape=(64,), value=float(wp.tile_argmin(a)[0])))
    wp.tile_store(out[group, 8], wp.tile_full(shape=(64,), value=float(wp.tile_argmax(a)[0])))
    wp.tile_store(out[group, 9], wp.tile_broadcast(wp.tile_dot(a, b), shape=(64,)))
    wp.tile_axpy(2.0, a, b)
    wp.tile_store(out[group, 10], b)
    idx = wp.tile_load(reverse, shape=64, storage="shared")
    wp.tile_store(out[group, 11], wp.tile_load_indexed(x[group], idx, shape=(64,)))
    wp.tile_store(out[group, 12], wp.tile_full(shape=(64,), value=wp.tile_extract(a, 17)))
    wp.tile_store(out[group, 13], wp.tile_arange(64))
    wp.tile_store(out[group, 14], wp.tile_full(shape=(64,), value=-3.5))
    wp.tile_store(out[group, 15], wp.tile_ones(shape=(64,), dtype=float))
    wp.tile_store(out[group, 16], wp.tile_zeros(shape=(64,), dtype=float))
    lhs = wp.tile_load(matrices[group], shape=(8, 8))
    rhs = wp.tile_load(other[group], shape=(8, 8))
    wp.tile_store(products[group, 0], wp.tile_transpose(lhs))
    wp.tile_store(products[group, 1], wp.tile_matmul(lhs, rhs))
    diagonal = wp.tile_load(y[group], shape=8)
    wp.tile_store(products[group, 2], wp.tile_diag_add(lhs, diagonal))
    keys = wp.tile_load(x[group], shape=64, storage="shared")
    values = wp.tile_load(y[group], shape=64, storage="shared")
    wp.tile_sort(keys, values)
    wp.tile_store(out[group, 17], keys)
    wp.tile_store(out[group, 18], values)


def generate():
    """Use distinct permutations to detect exchanges across block boundaries."""
    groups = np.arange(3)[:, None]
    lanes = np.arange(64)[None, :]
    a = ((lanes * 23 + groups * 17) % 64 - 32).astype(np.float32)
    b = ((lanes * 19 + groups * 7) % 37 - 17).astype(np.float32)
    inputs = [wp.array(x) for x in (a, b, a.reshape(3, 8, 8), b.reshape(3, 8, 8))]
    reverse = wp.array(np.arange(63, -1, -1, dtype=np.int32))
    out = wp.zeros((3, 19, 64), dtype=float)
    products = wp.zeros((3, 3, 8, 8), dtype=float)
    wp.launch_tiled(probes, dim=3, inputs=[*inputs, reverse, out, products], block_dim=64)
    values = np.concatenate([out.numpy(), products.numpy().reshape(3, 3, 64)], axis=1)
    for group, data in enumerate(values):
        yield a[group]
        yield b[group]
        yield from data


if __name__ == "__main__":
    with wp.ScopedDevice("cpu"):
        rows = [" ".join(format(float(v), ".9g") for v in row) for row in generate()]
    Path(__file__).with_suffix(".txt").write_text("\n".join(rows) + "\n", encoding="ascii")
