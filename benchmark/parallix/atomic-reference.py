"""Verify atomic reads, returned words and writes against Warp 1.20.1 CPU."""

import argparse
from pathlib import Path
import runpy
import secrets
import struct

import numpy as np
import warp as wp


binary_output = runpy.run_path(str(Path(__file__).with_name("reference-output.py")))["binary_output"]
Transitions = runpy.run_path(str(Path(__file__).with_name("program-coverage.py")))["Transitions"]
INDICES = (wp.int16, wp.int32, wp.int64, wp.int8, wp.uint16, wp.uint32, wp.uint64, wp.uint8)
OPS = (wp.atomic_add, wp.atomic_sub, wp.atomic_min, wp.atomic_max, wp.atomic_and,
       wp.atomic_or, wp.atomic_xor, wp.atomic_exch, wp.atomic_cas)
FIXED = 37
STEPS = 32
BATCH = 8192


def probe(idx_type, rank, dtype):
    """Use concrete integer overloads for rank one and generic overloads at higher ranks."""
    signed = idx_type in INDICES[:4]

    @wp.kernel(enable_backward=False)
    def run(a: wp.array(dtype=dtype, ndim=rank), b: wp.indexedarray(dtype=dtype, ndim=rank),
            output: wp.array2d[dtype]):
        t = wp.tid()
        if wp.static(rank == 1):
            c = wp.zeros(shape=3, dtype=dtype)
        elif wp.static(rank == 2):
            c = wp.zeros(shape=(3, 2), dtype=dtype)
        elif wp.static(rank == 3):
            c = wp.zeros(shape=(3, 2, 2), dtype=dtype)
        else:
            c = wp.zeros(shape=(3, 2, 2, 2), dtype=dtype)
        i = idx_type(t)
        p = idx_type(t % 3)
        j = idx_type(t % 2)
        k = idx_type((t // 2) % 2)
        l = idx_type((t // 4) % 2)
        if wp.static(signed):
            if t % 3 != 0:
                i = idx_type(t - FIXED)
                p = idx_type(t % 3 - 3)
                j = idx_type(t % 2 - 2)
                l = idx_type((t // 4) % 2 - 2)
        for s in range(wp.static(len(OPS))):
            v = dtype((t + 11) * (s + 3) * (1 - 2 * (s % 2)))
            match = dtype((t + 11) * 10 * -1 + t % 2)
            if wp.static(rank == 1):
                if wp.static(s == 8):
                    output[t, s * 6 + 0] = wp.atomic_cas(a, i, match, v)
                else:
                    output[t, s * 6 + 0] = wp.static(OPS[s])(a, i, v)
                output[t, s * 6 + 1] = a[i]
                if wp.static(s == 8):
                    output[t, s * 6 + 2] = wp.atomic_cas(b, i, match, v)
                else:
                    output[t, s * 6 + 2] = wp.static(OPS[s])(b, i, v)
                output[t, s * 6 + 3] = b[i]
                if wp.static(s == 8):
                    output[t, s * 6 + 4] = wp.atomic_cas(c, p, match, v)
                else:
                    output[t, s * 6 + 4] = wp.static(OPS[s])(c, p, v)
                output[t, s * 6 + 5] = c[p]
            elif wp.static(rank == 2):
                if wp.static(s == 8):
                    output[t, s * 6 + 0] = wp.atomic_cas(a, i, j, match, v)
                else:
                    output[t, s * 6 + 0] = wp.static(OPS[s])(a, i, j, v)
                output[t, s * 6 + 1] = a[i, j]
                if wp.static(s == 8):
                    output[t, s * 6 + 2] = wp.atomic_cas(b, i, j, match, v)
                else:
                    output[t, s * 6 + 2] = wp.static(OPS[s])(b, i, j, v)
                output[t, s * 6 + 3] = b[i, j]
                if wp.static(s == 8):
                    output[t, s * 6 + 4] = wp.atomic_cas(c, p, j, match, v)
                else:
                    output[t, s * 6 + 4] = wp.static(OPS[s])(c, p, j, v)
                output[t, s * 6 + 5] = c[p, j]
            elif wp.static(rank == 3):
                if wp.static(s == 8):
                    output[t, s * 6 + 0] = wp.atomic_cas(a, i, j, k, match, v)
                else:
                    output[t, s * 6 + 0] = wp.static(OPS[s])(a, i, j, k, v)
                output[t, s * 6 + 1] = a[i, j, k]
                if wp.static(s == 8):
                    output[t, s * 6 + 2] = wp.atomic_cas(b, i, j, k, match, v)
                else:
                    output[t, s * 6 + 2] = wp.static(OPS[s])(b, i, j, k, v)
                output[t, s * 6 + 3] = b[i, j, k]
                if wp.static(s == 8):
                    output[t, s * 6 + 4] = wp.atomic_cas(c, p, j, k, match, v)
                else:
                    output[t, s * 6 + 4] = wp.static(OPS[s])(c, p, j, k, v)
                output[t, s * 6 + 5] = c[p, j, k]
            elif wp.static(rank == 4):
                if wp.static(s == 8):
                    output[t, s * 6 + 0] = wp.atomic_cas(a, i, j, k, l, match, v)
                else:
                    output[t, s * 6 + 0] = wp.static(OPS[s])(a, i, j, k, l, v)
                output[t, s * 6 + 1] = a[i, j, k, l]
                if wp.static(s == 8):
                    output[t, s * 6 + 2] = wp.atomic_cas(b, i, j, k, l, match, v)
                else:
                    output[t, s * 6 + 2] = wp.static(OPS[s])(b, i, j, k, l, v)
                output[t, s * 6 + 3] = b[i, j, k, l]
                if wp.static(s == 8):
                    output[t, s * 6 + 4] = wp.atomic_cas(c, p, j, k, l, match, v)
                else:
                    output[t, s * 6 + 4] = wp.static(OPS[s])(c, p, j, k, l, v)
                output[t, s * 6 + 5] = c[p, j, k, l]

    return run


def fixed_words(stream):
    """Retain both logical results and every physical word, including untouched elements."""
    kernels = [probe(idx_type, 1, wp.uint32) for idx_type in INDICES]
    kernels += [probe(wp.int32, rank, wp.int32) for rank in (2, 3, 4)]
    for g, kernel in enumerate(kernels):
        rank = max(1, g - 6)
        shape = (FIXED,) + (2,) * (rank - 1)
        dtype = np.uint32 if rank == 1 else np.int32
        words = np.arange(np.prod(shape), dtype=dtype).reshape(shape)
        a = wp.array(words + 100)
        b = wp.array(words + 200)
        order = wp.array(np.arange(FIXED, dtype=np.int32)[::-1].copy())
        indexed = wp.indexedarray(b, [order] + [None] * (rank - 1))
        result = wp.empty((FIXED, 54), dtype=a.dtype)
        wp.launch(kernel, dim=FIXED, inputs=[a, indexed, result])
        raw = np.column_stack([v.numpy().reshape(FIXED, -1) for v in (result, a, b)])
        np.savetxt(stream, raw.view(np.uint32), fmt="%u")

    # Feed exact patterns to CAS and extrema, including equal and different NaN payloads.
    pairs = [(0, 0x80000000), (0x80000000, 0), (0x7fc12345, 0x7fc12345),
             (0xffc54321, 0x7fc12345), (0x3f800000, 0xffc54321),
             (0x7fc12345, 0xbf800000), (0xff800000, 0x7f800000),
             (1, 0x80000001), (0x80000001, 0x80000000)]
    pairs += [(i * 1597334677 % 2**32, i * 747796405 % 2**32)
              for i in range(1, FIXED - len(pairs) + 1)]
    bits = np.array(pairs, np.uint32)
    cells = wp.array(bits[:, 0].copy().view(np.float32))
    other = wp.array(bits[:, 1].copy().view(np.float32))
    output = wp.empty((FIXED, 18), dtype=wp.float32)
    wp.launch(floating, dim=FIXED, inputs=[cells, other, output])
    np.savetxt(stream, np.column_stack([bits, output.numpy().view(np.uint32)]), fmt="%u")


@wp.kernel(enable_backward=False)
def floating(a: wp.array[float], b: wp.array[float], out: wp.array2d[float]):
    """Check bit equality, extrema and ordered updates separately from arithmetic noise."""
    i = wp.tid()
    original = a[i]
    operand = b[i]
    out[i, 0] = wp.atomic_cas(a, i, operand, 3.25)
    out[i, 1] = a[i]
    out[i, 2] = wp.atomic_exch(a, i, original)
    out[i, 3] = a[i]
    out[i, 4] = wp.atomic_min(a, i, operand)
    out[i, 5] = a[i]
    out[i, 6] = wp.atomic_exch(a, i, original)
    out[i, 7] = a[i]
    out[i, 8] = wp.atomic_max(a, i, operand)
    out[i, 9] = a[i]
    out[i, 10] = wp.atomic_exch(a, i, original)
    out[i, 11] = a[i]
    out[i, 12] = wp.atomic_cas(a, i, original, 0.0625)
    out[i, 13] = a[i]
    out[i, 14] = wp.atomic_add(a, i, float(i) * -0.125)
    out[i, 15] = a[i]
    out[i, 16] = wp.atomic_sub(a, i, float(i) * -0.25)
    out[i, 17] = a[i]


def program(dtype):
    """Keep two global destinations per program, disjoint between programs."""
    integer = dtype != wp.float32
    unsigned = dtype == wp.uint32
    count = 9 if integer else 6

    @wp.kernel(enable_backward=False)
    def run(start: int, seed: int, steps: int, cells: wp.array[dtype], codes: wp.array2d[wp.uint8],
            result: wp.array2d[dtype]):
        i = wp.tid()
        state = wp.rand_init(seed, start + i)
        last = wp.randu(state)
        for j in range(steps):
            code = int(wp.randu(state) % wp.uint32(count))
            codes[i, j] = wp.uint8(code)
            a = wp.randu(state)
            b = wp.randu(state)
            slot = i * 2 + int((b ^ last) & wp.uint32(1))
            raw = a ^ last
            small = int(raw & wp.uint32(65535)) - 32768
            if wp.static(unsigned):
                value = raw
            elif wp.static(integer):
                # Bound signed arithmetic even after a full run of additions.
                value = small
            else:
                value = float(small)
                if (b & wp.uint32(2)) != wp.uint32(0):
                    value = value * 0.00000095367431640625
            if code == 0:
                old = wp.atomic_add(cells, slot, value)
            elif code == 1:
                old = wp.atomic_sub(cells, slot, value)
            elif code == 2:
                old = wp.atomic_min(cells, slot, value)
            elif code == 3:
                old = wp.atomic_max(cells, slot, value)
            elif code == 4:
                old = wp.atomic_exch(cells, slot, value)
            elif code == 5:
                expected = cells[slot]
                if (b & wp.uint32(4)) != wp.uint32(0):
                    expected = value
                old = wp.atomic_cas(cells, slot, expected, value)
            else:
                if wp.static(integer):
                    if code == 6:
                        old = wp.atomic_and(cells, slot, value)
                    elif code == 7:
                        old = wp.atomic_or(cells, slot, value)
                    else:
                        old = wp.atomic_xor(cells, slot, value)
                else:
                    old = dtype(0)
            result[i, 2 * j] = old
            result[i, 2 * j + 1] = cells[slot]
            last = wp.cast(old, wp.uint32)

    return run


def generate(stream, count, seed):
    """Require distinct programs, all ordered triples and per-position coverage by type."""
    prefixes = np.empty((count, 24), np.uint8)
    signed_seed = seed if seed < 2**31 else seed - 2**32
    kernels = [program(dtype) for dtype in (wp.uint32, wp.int32, wp.float32)]
    first_lane = 0
    for kernel, dtype, lanes in zip(kernels, (wp.uint32, wp.int32, wp.float32),
                                    (count // 4, count // 4, count // 2)):
        operators = 6 if dtype == wp.float32 else 9
        transitions = Transitions(operators)
        histogram = np.zeros((STEPS, operators), np.int64)
        for first in range(0, lanes, BATCH):
            size = min(lanes - first, BATCH)
            start = first_lane + first
            codes = wp.empty((size, STEPS), dtype=wp.uint8)
            cells = wp.zeros(2 * size, dtype=dtype)
            result = wp.empty((size, 2 * STEPS), dtype=dtype)
            wp.launch(kernel, dim=size, inputs=[start, signed_seed, STEPS, cells, codes, result])
            op = codes.numpy()
            transitions.observe(op)
            prefixes[start:start + size] = op[:, :24]
            for j in range(STEPS):
                histogram[j] += np.bincount(op[:, j], minlength=operators)
            stream.write(result.numpy().view(np.uint32).astype("<u4", copy=False).tobytes())
        transitions.report(dtype.__name__, lanes, STEPS, count == 1_000_000)
        if count == 1_000_000 and not histogram.all():
            raise ValueError("Missing atomic operation at one or more positions")
        print(dtype.__name__, "per-position frequencies", histogram.min(), histogram.max(),
              "opcode counts", *histogram.sum(axis=0))
        first_lane += lanes
    if len(np.unique(prefixes.view("V24"))) != count:
        raise ValueError("Duplicate atomic program prefix")
    print(f"Distinct prefixes {count}")


def main():
    """Write deterministic fixture rows or a replayable random stress stream."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check-overloads", action="store_true",
                        help="Trace compiler overload selection for the fixed cases")
    parser.add_argument("--stress", type=int)
    parser.add_argument("--seed", type=int)
    output = parser.add_mutually_exclusive_group()
    output.add_argument("--output", type=Path)
    output.add_argument("--output-fd", type=int, dest="output", help=argparse.SUPPRESS)
    args = parser.parse_args()
    if args.check_overloads and args.stress is not None:
        parser.error("Use --check-overloads with the fixed samples")
    if isinstance(args.output, int) and args.stress is None:
        parser.error("Binary stream requires --stress")
    if wp.__version__ != "1.20.1":
        raise RuntimeError("Use warp-lang 1.20.1 for the reference")
    with wp.ScopedDevice("cpu"):
        if args.stress is None:
            if args.seed is not None:
                parser.error("Fixed samples use a pinned seed")
            with (args.output or Path(__file__).with_suffix(".txt")).open("w", encoding="ascii") as f:
                if args.check_overloads:
                    verify = runpy.run_path(str(Path(__file__).with_name("registration-check.py")))["verify"]
                    verify(fixed_words, f, "atomic.", 198)
                else:
                    fixed_words(f)
            return
        if not (4 <= args.stress <= 1_000_000 and args.stress % 4 == 0 and args.output):
            parser.error("Use 4 to 1000000 programs in multiples of 4 with an explicit output")
        seed = secrets.randbits(32) if args.seed is None else args.seed
        if not 0 <= seed < 2**32:
            parser.error("Use a uint32 seed")
        print(f"warp={wp.__version__} seed={seed} programs={args.stress} steps={STEPS}", flush=True)
        with binary_output(args.output) as f:
            f.write(struct.pack("<8sIII", b"WP1201T1", seed, args.stress, STEPS))
            generate(f, args.stress, seed)


if __name__ == "__main__":
    main()
