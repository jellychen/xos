"""Generate signed stream, Poisson and lattice field probes on Warp 1.20.1 CPU."""

import argparse
from pathlib import Path
import runpy

import numpy as np
import warp as wp


@wp.kernel
def sample(words: wp.array2d[wp.uint32], rates: wp.array[float], fields: wp.array2d[float]):
    i = wp.tid()
    state = wp.rand_init(997, i)
    words[i, 0] = wp.uint32(wp.randi(state))
    words[i, 1] = wp.uint32(wp.randi(state, -913, 307))
    words[i, 6] = wp.randu(state)
    event = wp.rand_init(2026, i)
    words[i, 7] = wp.poisson(event, rates[i])
    words[i, 8] = wp.randu(event)
    x = float(i % 17 - 8) * 0.625
    y = float(i % 9 - 4) * 0.875
    z = float(i % 13 - 6) * 0.75
    seed = wp.rand_init(101, i)
    xy = wp.vec2(x, y)
    xyz = wp.vec3(x, y, z)
    octaves = wp.uint32(i % 4)
    fields[i, 0] = wp.noise(seed, x)
    fields[i, 1] = wp.pnoise(seed, x, 3)
    fields[i, 2] = wp.noise(seed, xy)
    fields[i, 3] = wp.pnoise(seed, xy, 3, 2)
    flow = wp.curlnoise(seed, xy, octaves, 2.0, 0.5)
    fields[i, 4] = flow[0]
    fields[i, 5] = flow[1]
    fields[i, 6] = wp.noise(seed, xyz)
    fields[i, 7] = wp.pnoise(seed, xyz, 3, 2, 4)
    wind = wp.curlnoise(seed, xyz, octaves, 1.5, 0.25)
    for axis in range(3):
        fields[i, 8 + axis] = wind[axis]


@wp.kernel
def random_tile(words: wp.array2d[wp.uint32], values: wp.array2d[float]):
    # A CPU tile has one physical thread. Shifting the seed by the lane index
    # recreates one register of a 64-thread CUDA block in each CPU invocation.
    i = wp.tid()
    seed = wp.rand_init(42, i // 64) + wp.uint32(i % 64)
    a = wp.tile_randi(shape=1, rng=seed)
    b = wp.tile_randi(shape=1, rng=seed, min=-27, max=6)
    c = wp.tile_randf(shape=1, rng=seed)
    d = wp.tile_randf(shape=1, rng=seed, min=-2.0, max=6.0)
    words[i, 2] = wp.uint32(a[0])
    words[i, 3] = wp.uint32(b[0])
    values[i, 0] = c[0]
    values[i, 1] = d[0]


def generate():
    """Use two complete blocks and three active lanes in a final block."""
    n = 131
    rates = np.resize(np.array([0, 0.125, 1, 4, 9.75, 10, 17, 64, 257, 4096], np.float32), n)
    words = wp.zeros((n, 9), dtype=wp.uint32)
    values = wp.zeros((n, 2), dtype=float)
    fields = wp.zeros((n, 11), dtype=float)
    wp.launch(sample, dim=n, inputs=[words, wp.array(rates), fields])
    wp.launch_tiled(random_tile, dim=n, block_dim=64, inputs=[words, values])
    unsigned = words.numpy().copy()
    unsigned[:, 4:6] = values.numpy().view(np.uint32)
    return np.column_stack((unsigned, rates, fields.numpy()))


def write(stream):
    """Preserve the exact integer words and enough digits to restore each binary32 field."""
    np.savetxt(stream, generate(), fmt=["%d"] * 9 + ["%.9g"] * 12)


def main():
    """Regenerate the sample and optionally inspect the overloads chosen by Warp."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, default=Path(__file__).with_suffix(".txt"))
    parser.add_argument("--check-overloads", action="store_true")
    args = parser.parse_args()
    if wp.__version__ != "1.20.1":
        raise RuntimeError("Expected Warp 1.20.1")
    with wp.ScopedDevice("cpu"), args.output.open("w", encoding="ascii") as stream:
        if args.check_overloads:
            verify = runpy.run_path(str(Path(__file__).with_name("registration-check.py")))["verify"]
            verify(write, stream, ("random.stream", "random.field"), 16)
        else:
            write(stream)


if __name__ == "__main__":
    main()
