"""Generate a million signed polar stretch tensors and pullbacks on Warp CPU."""

import argparse
from hashlib import sha256
from pathlib import Path
import sys

import numpy as np
import warp as wp


@wp.kernel
def stretch(x: wp.array[wp.mat33], y: wp.array[wp.mat33]):
    i = wp.tid()
    a = x[i]
    u, sigma, v = wp.svd3(a)
    rotation = u * wp.transpose(v)
    y[i] = wp.transpose(rotation) * a


def generate(path):
    """Use independent full matrix cotangents, including on singular inputs."""
    count, seed = 1_000_000, 3290129123
    rng = np.random.default_rng(seed)
    identity = np.eye(3, dtype=np.float32)
    data = rng.uniform(-0.75, 0.75, size=(count, 3, 3)).astype(np.float32) + identity
    data[::5, :, 0] *= -1
    data[::37, :, 2] = data[::37, :, 0]
    data[::101, 1, :] = 0
    data[:4] = [np.zeros_like(identity), identity, -identity, [[1, 0.5, 2], [0, 1, 0], [0, 0, 1]]]
    weights = rng.uniform(-1, 1, size=data.shape).astype(np.float32)
    x = wp.array(data, dtype=wp.mat33, requires_grad=True)
    y = wp.empty(count, dtype=wp.mat33, requires_grad=True)
    with wp.Tape() as tape:
        wp.launch(stretch, count, inputs=[x], outputs=[y])
    tape.backward(grads={y: wp.array(weights, dtype=wp.mat33)})
    slopes = x.grad.numpy()
    if not np.all(np.any(np.isfinite(slopes) & (slopes != 0), axis=0)):
        raise ValueError("Inactive polar derivative")
    with path.open("wb") as stream:
        np.array([count, seed], dtype="<u4").tofile(stream)
        for start in range(0, count, 20000):
            block = slice(start, start + 20000)
            np.stack((data[block], weights[block]), axis=1).tofile(stream)
            np.stack((y.numpy()[block], slopes[block]), axis=1).tofile(stream)
    digest = sha256()
    with path.open("rb") as stream:
        for block in iter(lambda: stream.read(1048576), b""):
            digest.update(block)
    if digest.hexdigest() != "31743ad54f3c8c51f0edfae0993978660a748b210cf158cdb937a11a5ebf86be":
        raise ValueError("Changed Warp polar reference")
    print("Warp polar reference", count, seed, digest.hexdigest())


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    if wp.__version__ != "1.20.1" or sys.byteorder != "little":
        raise RuntimeError("Expected little-endian Warp 1.20.1")
    wp.config.cache_kernels = False
    with wp.ScopedDevice("cpu"):
        generate(args.output)
