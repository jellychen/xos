"""Generate row-major f32 decomposition samples with the Warp 1.20.1 CPU implementation."""

from pathlib import Path

import numpy as np
import warp as wp


@wp.kernel
def small(a: wp.array[wp.mat22], b: wp.array[wp.mat33], h: wp.array[wp.mat33], out: wp.array2d[float]):
    t = wp.tid()
    left, scale, right = wp.svd2(a[t])
    u, sigma, v = wp.svd3(b[t])
    q, r = wp.qr3(b[t])
    basis, values = wp.eig3(h[t])
    for j in range(2):
        out[t, 4+j] = scale[j]
        for k in range(2):
            out[t, 2*j+k] = left[j, k]
            out[t, 6+2*j+k] = right[j, k]
    for i in range(3):
        out[t, 19+i] = sigma[i]
        out[t, 58+i] = values[i]
        for j in range(3):
            out[t, 10+3*i+j] = u[i, j]
            out[t, 22+3*i+j] = v[i, j]
            out[t, 31+3*i+j] = q[i, j]
            out[t, 40+3*i+j] = r[i, j]
            out[t, 49+3*i+j] = basis[i, j]


@wp.kernel
def blocks(data: wp.array3d[float], output: wp.array4d[float], swaps: wp.array3d[int], status: wp.array2d[int]):
    t = wp.tid()
    a = wp.tile_load(data[t], shape=(8, 8), storage="shared")
    lu, p, i = wp.tile_lu(a)
    lower, pl, il = wp.tile_ldlt(a)
    upper, pu, iu = wp.tile_ldlt(a, fill_mode="upper")
    wp.tile_store(output[t, 0], lu)
    wp.tile_store(output[t, 1], lower)
    wp.tile_store(output[t, 2], upper)
    wp.tile_store(swaps[t, 0], p)
    wp.tile_store(swaps[t, 1], pl)
    wp.tile_store(swaps[t, 2], pu)
    status[t, 0] = i[0]
    status[t, 1] = il[0]
    status[t, 2] = iu[0]


def generate():
    """Cover repeated and signed spectra, zero columns, row swaps and coupled pivots."""
    rng = np.random.default_rng(701)
    a = rng.integers(-12, 13, (32, 2, 2)).astype(np.float32) / 4
    b = rng.integers(-12, 13, (32, 3, 3)).astype(np.float32) / 4
    a[:8] = [np.zeros((2, 2)), np.eye(2), np.diag([-2, 2]), np.ones((2, 2)),
             [[0, -2], [1, 0]], [[-3, 2], [6, -4]], a[6] * 1.e-14, a[7] * 1.e16]
    b[:6] = [np.zeros((3, 3)), np.eye(3), np.diag([2, 1, -4]), np.ones((3, 3)),
             [[0, 0, 1], [1, 0, 0], [0, 1, 0]], [[2, -1, 0], [0, 4, 0], [2, 0, 0]]]
    h = (b + b.transpose(0, 2, 1)) / 2
    out = wp.zeros((32, 61), dtype=float)
    wp.launch(small, dim=32, inputs=[wp.array(a, dtype=wp.mat22), wp.array(b, dtype=wp.mat33),
                                    wp.array(h, dtype=wp.mat33), out])
    rows = np.hstack([a.reshape(32, 4), b.reshape(32, 9), h.reshape(32, 9), out.numpy()])

    # Lower and upper storage are deliberately different in the general cases.
    data = rng.integers(-16, 17, (12, 8, 8)).astype(np.float32) / 4
    data[0] = np.eye(8)
    data[1] = 0
    data[2] = np.eye(8)[::-1]
    data[3] = np.diag([3, 2, -1, 0, -2, 7, 0, 1])
    data[4] = np.ones((8, 8))
    data[5] = np.diag([0, 2, 3, 4, -1, 6, 7, 8])
    data[5, 0, 7] = data[5, 7, 0] = 1
    # The pivot determinant underflows or overflows, but its multipliers are finite.
    extreme = np.eye(8, dtype=np.float32)
    extreme[:3, :3] = [[0, 1, 0.25], [1, 0, -0.5], [0.25, -0.5, 1]]
    data = np.concatenate([data, np.ldexp(extreme[None], np.array([-80, 80])[:, None, None])])
    count = len(data)
    output = wp.zeros((count, 3, 8, 8), dtype=float)
    swaps = wp.zeros((count, 3, 8), dtype=int)
    status = wp.zeros((count, 3), dtype=int)
    wp.launch_tiled(blocks, dim=count, block_dim=64, inputs=[wp.array(data), output, swaps, status])
    tiles = np.concatenate([output.numpy().reshape(count, 3, 64), swaps.numpy(),
                            status.numpy().reshape(count, 3, 1)], axis=2)
    return rows, np.hstack([data.reshape(count, 64), tiles.reshape(count, 219)])


if __name__ == "__main__":
    if wp.__version__ != "1.20.1":
        raise RuntimeError("Expected Warp 1.20.1")
    with wp.ScopedDevice("cpu"):
        samples, tiles = generate()
    assert np.isfinite(samples).all() and np.isfinite(tiles).all()
    np.savetxt(Path(__file__).with_suffix(".txt"), samples, fmt="%.9g")
    np.savetxt(Path(__file__).with_name("tile-pivot-reference.txt"), tiles, fmt="%.9g")
