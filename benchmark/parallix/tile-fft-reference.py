"""Record unnormalized forward and inverse complex transforms on Warp 1.20.1 CPU."""

from pathlib import Path

import numpy as np
import warp as wp


@wp.kernel
def transform(
    signal: wp.array2d[wp.vec2f],
    forward: wp.array2d[wp.vec2f],
    inverse: wp.array2d[wp.vec2f],
    restored: wp.array2d[wp.vec2f],
):
    group = wp.tid()
    data = wp.tile_load(signal, shape=(1, 64), offset=(group, 0))
    wp.tile_fft(data)
    wp.tile_store(forward, data, offset=(group, 0))
    wp.tile_ifft(data)
    wp.tile_store(restored, data, offset=(group, 0))
    spectrum = wp.tile_load(signal, shape=(1, 64), offset=(group, 0))
    wp.tile_ifft(spectrum)
    wp.tile_store(inverse, spectrum, offset=(group, 0))


def generate():
    """Exercise a shifted impulse, DC, a single complex tone and general complex data."""
    lane = np.arange(64)
    data = np.zeros((4, 64), dtype=np.complex64)
    data[0, 7] = 1.0 + 0.5j
    data[1] = 0.5 - 0.25j
    data[2] = (1j) ** (lane % 4)
    data[3] = ((19 * lane % 31) - 15 + 1j * (lane * 13 % 23 - 11)) / 16.0
    signal = wp.array(data.view(np.float32).reshape(4, 64, 2), dtype=wp.vec2f)
    outputs = [wp.empty_like(signal) for _ in range(3)]
    wp.launch_tiled(transform, dim=4, inputs=[signal, *outputs], block_dim=64)

    # Verify the sign and scaling independently of the Warp code path.
    fwd, inv, pair = (x.numpy().view(np.complex64).reshape(data.shape) for x in outputs)
    reference = data.astype(np.complex128)
    np.testing.assert_allclose(fwd, np.fft.fft(reference), rtol=2e-6, atol=1e-5)
    np.testing.assert_allclose(inv, np.fft.ifft(reference) * 64, rtol=2e-6, atol=1e-5)
    np.testing.assert_allclose(pair, reference * 64, rtol=4e-6, atol=2e-5)
    return np.hstack([x.numpy().reshape(-1, 2) for x in (signal, *outputs)])


if __name__ == "__main__":
    if wp.__version__ != "1.20.1":
        raise RuntimeError("Expected Warp 1.20.1")
    with wp.ScopedDevice("cpu"):
        data = generate()
    np.savetxt(Path(__file__).with_suffix(".txt"), data, fmt="%.9g")
