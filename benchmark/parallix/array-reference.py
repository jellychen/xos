"""Check fixed arrays and storage reinterpretation with Warp 1.20.1 on CPU."""

import argparse
from pathlib import Path

import numpy as np
import warp as wp

WIDTH = 3


@wp.kernel
def private_array(x: wp.array[float], out: wp.array2d[float]):
    t = wp.tid()
    a = wp.empty(shape=(2, 3), dtype=float)
    for i in range(6):
        a[i // 3, i % 3] = x[t] + float(i)
    words = wp.array(ptr=a.ptr, shape=(6,), dtype=wp.float32)
    slot = (t * 7 + 2) % 6
    out[0, t] = a[slot // 3, slot % 3]
    sign = wp.uint32(1) << wp.uint32(31)
    words[slot] = wp.cast(wp.cast(words[slot], wp.uint32) ^ sign, wp.float32)
    out[1, t] = a[slot // 3, slot % 3]
    out[2, t] = words[(slot + 5) % 6]
    out[3, t] = float(len(a) * 10 + len(words))

    # A variable loop count forces zero initialization inside the loop.
    total = float(0.0)
    for j in range(1 + t % 4):
        b = wp.zeros(shape=4, dtype=wp.uint32)
        b[j] = wp.uint32(t + j)
        total += float(b[(j + 3) % 4] + b[j])
    out[4, t] = total

    size = wp.static(WIDTH * 2)
    factor = wp.static(0.5 * WIDTH)
    out[5, t] = factor * wp.cast(wp.cast(x[t], wp.uint32), wp.float32) + float(size)


@wp.kernel
def cross_type(x: wp.array[float], out: wp.array2d[float]):
    t = wp.tid()
    a = wp.empty(shape=(2, 3), dtype=float)
    for i in range(6):
        a[i // 3, i % 3] = x[t] + float(i)
    words = wp.array(ptr=a.ptr, shape=(6,), dtype=wp.uint32)
    slot = (t * 7 + 2) % 6
    out[0, t] = a[slot // 3, slot % 3]
    sign = wp.uint32(1) << wp.uint32(31)
    words[slot] = words[slot] ^ sign
    out[1, t] = wp.cast(words[slot], wp.float32)
    out[2, t] = a[slot // 3, slot % 3]


def probe_alias():
    """Report cross-type reads separately, without overwriting the portable reference."""
    data = np.arange(133, dtype=np.float32) * 0.25 - 15.125
    out = wp.zeros((3, len(data)), dtype=float)
    wp.launch(cross_type, dim=len(data), inputs=[wp.array(data), out])
    before, through_word, through_float = out.numpy().view(np.uint32)
    flipped = before ^ np.uint32(0x80000000)
    print(f"Changed sign via u32 view: {np.count_nonzero(through_word == flipped)}/{len(data)}")
    print(f"Changed sign via f32 base: {np.count_nonzero(through_float == flipped)}/{len(data)}")
    print(f"Retained old f32 value: {np.count_nonzero(through_float == before)}/{len(data)}")


def generate():
    """Exercise both signs, every slot and a partial third group."""
    data = (np.arange(133, dtype=np.float32) * 0.25 - 15.125)
    x = wp.array(data)
    output = wp.zeros((6, len(data)), dtype=float)
    wp.launch(private_array, dim=len(data), inputs=[x, output])
    result = output.numpy()
    t = np.arange(len(data))
    slot = (t * 7 + 2) % 6
    loops = t % 4 + 1
    expected = [data + slot, -(data + slot), data + (slot + 5) % 6,
                np.full(133, 26), loops * t + loops * (loops - 1) // 2, data * 1.5 + 6]
    np.testing.assert_array_equal(result, expected)
    return np.vstack([data, result])


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--probe-alias", action="store_true", help="Inspect cross-type alias visibility")
    args = parser.parse_args()
    if wp.__version__ != "1.20.1":
        raise RuntimeError("Expected Warp 1.20.1")
    with wp.ScopedDevice("cpu"):
        if args.probe_alias:
            probe_alias()
        else:
            np.savetxt(Path(__file__).with_suffix(".txt"), generate(), fmt="%.9g")
