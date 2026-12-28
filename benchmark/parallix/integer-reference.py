"""Run integer expression chains against all eight Warp CPU scalar integer types."""

import argparse
from pathlib import Path
import runpy
import secrets
import struct

import numpy as np
import warp as wp


binary_output = runpy.run_path(str(Path(__file__).with_name("reference-output.py")))["binary_output"]
Transitions = runpy.run_path(str(Path(__file__).with_name("program-coverage.py")))["Transitions"]


TYPES = ("int8", "uint8", "int16", "uint16", "int32", "uint32", "int64", "uint64")
STEPS = 32
BATCH = 8192
FIXED_SEED = 3480491977


def program(name):
    """Specialize every operator at its true input width including signed division."""
    dtype = getattr(wp, name)
    bits = np.dtype(name).itemsize * 8
    unsigned = getattr(wp, f"uint{bits}")
    signed = name.startswith("int")

    @wp.kernel(enable_backward=False)
    def run(start: int, seed: int, fixed: int, steps: int, codes: wp.array2d[wp.uint8],
            result: wp.array2d[wp.uint64], converted: wp.array2d[float]):
        i = wp.tid()
        lane = start + i
        state = wp.rand_init(seed, lane)
        lo = wp.randu(state)
        hi = wp.randu(state)
        initial = dtype(wp.uint64(lo) | (wp.uint64(hi) << wp.uint64(32)))
        # Fixed cases pin sign transitions, zero, all ones and word boundaries.
        if fixed != 0:
            if i == 0:
                initial = dtype(0)
            elif i == 1:
                initial = dtype(1)
            elif i == 2:
                initial = ~dtype(0)
            elif i == 3:
                initial = dtype(wp.uint64(1) << wp.uint64(bits - 1))
            elif i == 4:
                initial = dtype((wp.uint64(1) << wp.uint64(bits - 1)) - wp.uint64(1))
            elif i == 5:
                initial = dtype(~wp.uint32(0))
            elif i == 6:
                initial = dtype(wp.uint64(1) << wp.uint64(32))
            elif i <= 9:
                # A tie and its two immediate neighbors at exponent 62.
                initial = dtype((wp.uint64(1) << wp.uint64(62)) + (wp.uint64(1) << wp.uint64(38))
                                + wp.uint64(i) - wp.uint64(8))
        x = initial
        previous = ~initial
        for j in range(steps):
            op = int(wp.randu(state) % wp.uint32(steps))
            if fixed != 0:
                op = j
                x = initial
            codes[i, j] = wp.uint8(op)
            a = wp.randu(state)
            b = wp.randu(state)
            raw = dtype(wp.uint64(a) | (wp.uint64(b) << wp.uint64(32)))
            y = raw ^ previous
            if (a & wp.uint32(4)) == wp.uint32(0):
                y = y >> dtype(bits - 5)
            shift = dtype(b & wp.uint32(bits - 1))
            if fixed != 0 and i < 7:
                shift = dtype((i * 11) & (bits - 1))
                if i == 2:
                    shift = dtype(bits - 1)
                if i == 3:
                    y = dtype(3)
                if i == 4:
                    y = ~dtype(2)
            # Avoid zero division and signed minimum divided by -1. Narrow
            # shifted terms also keep signed add/sub/mul in the defined range.
            divisor = wp.where(y, y, dtype(1))
            lhs = x
            rhs = y
            product_l = x
            product_r = y
            magnitude = x
            left = x
            if wp.static(signed):
                if divisor == ~dtype(0):
                    divisor = dtype(1)
                lhs = x >> dtype(1)
                rhs = y >> dtype(1)
                product_l = x >> dtype(bits // 2)
                product_r = y >> dtype(bits // 2)
                minimum = dtype(wp.uint64(1) << wp.uint64(bits - 1))
                if magnitude == minimum:
                    magnitude = magnitude ^ dtype(1)
                left = x & ((~minimum) >> shift)
            z = x
            if op == 0:
                z = lhs + rhs
            elif op == 1:
                z = lhs - rhs
            elif op == 2:
                z = product_l * product_r
            elif op == 3:
                z = x / divisor
            elif op == 4:
                z = x // divisor
            elif op == 5:
                z = x % divisor
            elif op == 6:
                z = +x
            elif op == 7:
                z = -magnitude
            elif op == 8:
                z = x & y
            elif op == 9:
                z = x | y
            elif op == 10:
                z = x ^ y
            elif op == 11:
                z = ~x
            elif op == 12:
                z = left << shift
            elif op == 13:
                z = x >> shift
            elif op == 14:
                z = wp.abs(magnitude)
            elif op == 15:
                z = wp.min(x, y)
            elif op == 16:
                z = wp.max(x, y)
            elif op == 17:
                z = wp.clamp(x, y, raw)
            elif op == 18:
                z = wp.sign(x)
            elif op == 19:
                z = wp.step(x)
            elif op == 20:
                z = wp.nonzero(x)
            elif op == 21:
                z = dtype(wp.bit_count(x))
            elif op == 22:
                z = wp.where(x, raw, previous)
            elif op == 23:
                z = dtype(not x)
            elif op == 24:
                z = wp.where(x <= raw, y, ~previous)
            elif op == 25:
                z = (x ^ y) & (~raw | previous)
            elif op == 26:
                z = wp.min(x ^ raw, wp.max(previous, y))
            elif op == 27:
                z = (product_l * product_r) ^ (lhs + rhs)
            elif op == 28:
                z = (x >> shift) ^ (left << shift)
            elif op == 29:
                z = wp.where(x < y, previous ^ x, raw & x)
            elif op == 30:
                z = dtype(wp.bit_count(x ^ previous)) ^ raw
            else:
                z = wp.clamp(x, wp.min(y, previous), wp.max(y, previous)) ^ raw
            result[i, j] = wp.uint64(unsigned(z))
            if j % 8 == 0:
                converted[i, j // 8] = wp.float32(x)
            previous = x
            x = z

    return run


def generate(stream, count, seed, fixed):
    """Reject duplicate program prefixes and holes in type/position/opcode coverage."""
    prefixes = np.empty((count, 16), np.uint8)
    histogram = np.zeros((len(TYPES), STEPS, STEPS), np.int64)
    signed_seed = seed if seed < 2**31 else seed - 2**32
    lanes = count // len(TYPES)
    for group, name in enumerate(TYPES):
        transitions = Transitions(STEPS)
        kernel = program(name)
        for first in range(0, lanes, BATCH):
            size = min(lanes - first, BATCH)
            start = group * lanes + first
            codes = wp.empty((size, STEPS), dtype=wp.uint8)
            result = wp.empty((size, STEPS), dtype=wp.uint64)
            converted = wp.empty((size, STEPS // 8), dtype=wp.float32)
            wp.launch(kernel, dim=size, inputs=[start, signed_seed, int(fixed), STEPS, codes, result, converted])
            words = result.numpy()
            words = (words.astype("<u4") if np.dtype(name).itemsize < 8
                     else words.astype("<u8", copy=False).view("<u4"))
            words = np.column_stack([words, converted.numpy().view("<u4")])
            if fixed:
                np.savetxt(stream, words, fmt="%u")
                continue
            op = codes.numpy()
            transitions.observe(op)
            prefixes[start:start + size] = op[:, :16]
            for j in range(STEPS):
                histogram[group, j] += np.bincount(op[:, j], minlength=STEPS)
            stream.write(words.tobytes())
        if not fixed:
            transitions.report(name, lanes, STEPS, count == 1_000_000)
    if fixed:
        return
    if len(np.unique(prefixes.view("V16"))) != count:
        raise ValueError("Duplicate integer program prefix")
    if count == 1_000_000 and not histogram.all():
        raise ValueError("Missing integer operator at one or more positions")
    print(f"Distinct prefixes {count}, per-type position frequencies {histogram.min()}..{histogram.max()}")
    for name, group in zip(TYPES, histogram):
        print(name, "opcode counts", *group.sum(axis=0))


def main():
    """Write deterministic fixture rows or a replayable random stress stream."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stress", type=int)
    parser.add_argument("--seed", type=int)
    output = parser.add_mutually_exclusive_group()
    output.add_argument("--output", type=Path)
    output.add_argument("--output-fd", type=int, dest="output", help=argparse.SUPPRESS)
    args = parser.parse_args()
    if isinstance(args.output, int) and args.stress is None:
        parser.error("Binary stream requires --stress")
    if wp.__version__ != "1.20.1":
        raise RuntimeError("Use warp-lang 1.20.1 for the reference")
    with wp.ScopedDevice("cpu"):
        if args.stress is None:
            if args.seed is not None:
                parser.error("Fixed samples use a pinned seed")
            with (args.output or Path(__file__).with_suffix(".txt")).open("w", encoding="ascii") as f:
                generate(f, 37 * len(TYPES), FIXED_SEED, True)
            return
        if not (8 <= args.stress <= 1_000_000 and args.stress % 8 == 0 and args.output):
            parser.error("Use 8 to 1000000 programs in multiples of 8 with an explicit output")
        seed = secrets.randbits(32) if args.seed is None else args.seed
        if not 0 <= seed < 2**32:
            parser.error("Use a uint32 seed")
        print(f"warp={wp.__version__} seed={seed} programs={args.stress} steps={STEPS}", flush=True)
        with binary_output(args.output) as f:
            f.write(struct.pack("<8sIII", b"WP1201I1", seed, args.stress, STEPS))
            generate(f, args.stress, seed, False)


if __name__ == "__main__":
    main()

