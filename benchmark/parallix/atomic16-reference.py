"""Create CPU reference words for every FP16 and BF16 atomic operand encoding."""

import argparse
from pathlib import Path
import struct
import sys

import numpy as np
import warp as wp


def program(dtype, op):
    """Take the old value once and differentiate only the new destination."""
    @wp.kernel(module="unique")
    def update(src: wp.array[dtype], dest: wp.array[dtype], old: wp.array[dtype]):
        i = wp.tid()
        if wp.static(op == "add"):
            old[i] = wp.atomic_add(dest, i, src[i])
        elif wp.static(op == "sub"):
            old[i] = wp.atomic_sub(dest, i, src[i])
        elif wp.static(op == "min"):
            old[i] = wp.atomic_min(dest, i, src[i])
        else:
            old[i] = wp.atomic_max(dest, i, src[i])
    return update


def encode(raw, dtype, grad=True):
    """Avoid a host float conversion that could change a signaling NaN."""
    array = wp.array(raw).view(dtype)
    array.requires_grad = grad
    return array


def decode(array):
    return array.view(wp.uint16).numpy()


def generate(stream, seed):
    """Combine each encoding with zeros, its exact inverse, itself and a random permutation."""
    rng = np.random.default_rng(seed)
    bits = np.arange(65536, dtype=np.uint16)
    plus = np.zeros_like(bits)
    minus = plus ^ 0x8000
    cell = np.tile(bits, 5)
    operand = np.concatenate((plus, minus, bits, bits ^ 0x8000, rng.permutation(bits)))
    stream.write(struct.pack("<4sII", b"PA16", seed, len(cell)))
    for dtype in (wp.float16, wp.bfloat16):
        limit = 0x7c00 if dtype == wp.float16 else 0x7f80
        weight = rng.integers(1, limit, size=cell.shape, dtype="u2") | (cell & 0x8000)
        weight[:limit - 1] = bits[1:limit]
        weight[65536:65536 + limit - 1] = bits[1:limit] | 0x8000
        operations = ("add", "sub") if dtype == wp.float16 else ("add", "sub", "min", "max")
        for op in operations:
            src = encode(operand, dtype)
            dest = encode(cell, dtype)
            old = wp.empty_like(dest, requires_grad=False)
            with wp.Tape() as tape:
                wp.launch(program(dtype, op), dim=len(cell), inputs=[src], outputs=[dest, old])
            tape.backward(grads={dest: encode(weight, dtype, False)})
            raw = np.column_stack((cell, operand, weight, decode(old), decode(dest), decode(src.grad)))
            if not np.array_equal(raw[:, 0], raw[:, 3]) or not np.any(raw[:, 5]):
                raise ValueError("Missing primal or reverse evidence")
            print(dtype.__name__, op, raw.shape, np.count_nonzero(raw[:, 5]), flush=True)
            stream.write(raw.tobytes())


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", required=True, type=Path)
    parser.add_argument("--seed", type=int, default=2983216147)
    args = parser.parse_args()
    if wp.__version__ != "1.20.1" or sys.byteorder != "little" or not 0 <= args.seed < 2**32:
        parser.error("Use little-endian Warp 1.20.1 with a u32 seed")
    with wp.ScopedDevice("cpu"), args.output.open("xb") as stream:
        generate(stream, args.seed)


if __name__ == "__main__":
    main()

