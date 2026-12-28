"""Generate a seeded nested-loop reference with Warp CPU."""

import argparse
from pathlib import Path

import numpy as np
import warp as wp


@wp.kernel
def prefix(values: wp.array[wp.float32], result: wp.array[wp.float32]):
    lane = wp.tid()
    total = float(0.0)
    for j in range(values.shape[0]):
        if j <= lane:
            k = int(0)
            while k < j % 4:
                total += values[j]
                k += 1
    result[lane] = total


@wp.kernel
def histogram(words: wp.array[wp.uint32], state: wp.array[wp.uint32], bins: wp.array[wp.uint32]):
    lane = wp.tid()
    if lane < words.shape[0]:
        word = words[lane]
        previous = wp.atomic_cas(state, lane, wp.uint32(0), word)
        bucket = (state[lane] ^ previous) % wp.uint32(13)
        wp.atomic_add(bins, bucket, word)


def main():
    """Save raw input and output words, including a partial final workgroup."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, default=Path(__file__).with_suffix(".txt"))
    args = parser.parse_args()
    if wp.__version__ != "1.20.1":
        raise RuntimeError("Use warp-lang 1.20.1 for the reference")
    with wp.ScopedDevice("cpu"):
        rng = np.random.default_rng(192073)
        inputs = rng.uniform(-8, 8, 257).astype("<f4")
        result = wp.empty(len(inputs), dtype=wp.float32)
        wp.launch(prefix, dim=len(inputs), inputs=[wp.array(inputs)], outputs=[result])
        # One owner per state slot makes the old value deterministic.
        # Shared bins are compared only after all wrapping updates complete.
        initial = np.zeros(len(inputs), dtype="<u4")
        initial[1::2] = 0xffffffff
        state = wp.array(initial.copy())
        bins = wp.zeros(13, dtype=wp.uint32)
        wp.launch(histogram, dim=len(inputs) + 2,
                  inputs=[wp.array(inputs.view("<u4")), state, bins])
        with args.output.open("w", encoding="ascii") as stream:
            rows = np.column_stack([inputs.view("<u4"), result.numpy().view("<u4"), state.numpy()])
            np.savetxt(stream, rows, fmt="%u")
            np.savetxt(stream, bins.numpy(), fmt="%u")


if __name__ == "__main__":
    main()
