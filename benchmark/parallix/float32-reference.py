"""Check binary32 scalar arithmetic and every ordered pair of nine exceptional words."""

import argparse
from pathlib import Path
import runpy

import numpy as np
import warp as wp


LANES = 37
COLUMNS = 31


@wp.kernel(enable_backward=False)
def program(inputs: wp.array2d[wp.float32], pairs: wp.array2d[wp.uint32],
            out: wp.array2d[wp.float32]):
    """Compute an independent word per operation and three full-range remainders per lane."""
    i = wp.tid()
    x = inputs[i, 0]
    y = inputs[i, 1]
    t = inputs[i, 2]
    e = wp.cast(pairs[i, 0], wp.float32)
    out[i, 0] = x + y
    out[i, 1] = x - y
    out[i, 2] = x * y
    out[i, 3] = x / y
    out[i, 4] = x // y
    out[i, 5] = x % y
    out[i, 6] = -x
    out[i, 7] = +x
    out[i, 8] = wp.abs(x)
    out[i, 9] = wp.cbrt(x)
    out[i, 10] = wp.ceil(x)
    out[i, 11] = wp.clamp(x, t, y)
    out[i, 12] = wp.copysign(y, x)
    out[i, 13] = wp.floor(x)
    out[i, 14] = wp.frac(x)
    out[i, 15] = wp.lerp(x, y, t)
    out[i, 16] = wp.nonzero(x)
    out[i, 17] = wp.rint(x)
    out[i, 18] = wp.round(x)
    out[i, 19] = wp.sign(x)
    out[i, 20] = wp.smoothstep(t, y, x)
    out[i, 21] = wp.sqrt(y)
    out[i, 22] = wp.step(x)
    out[i, 23] = wp.trunc(x)
    out[i, 24] = wp.value(x)
    out[i, 25] = wp.float32(wp.isfinite(e))
    out[i, 26] = wp.float32(wp.isinf(e))
    out[i, 27] = wp.float32(wp.isnan(e))
    # Use static positions so address arithmetic cannot accidentally
    # be counted as scalar add and multiply overloads in the trace.
    out[i, 28] = wp.cast(pairs[i, 0], wp.float32) % wp.cast(pairs[i, 1], wp.float32)
    out[i, 29] = wp.cast(pairs[i, 2], wp.float32) % wp.cast(pairs[i, 3], wp.float32)
    out[i, 30] = wp.cast(pairs[i, 4], wp.float32) % wp.cast(pairs[i, 5], wp.float32)


def generate(stream):
    """Cover finite arithmetic, both zero signs and quiet versus signaling NaN precedence."""
    rng = np.random.default_rng(57341305)
    inputs = rng.uniform([-8, 1.1, 0.125], [8, 4, 0.875], (LANES, 3)).astype("<f4")
    inputs[:12, 0] = [-0., 0., -0.5, 0.5, 1.5, 2.5, -2.5, 1, -1, 0.25, -0.75, -2]
    inputs[:5, 1] = [2, 1, 0.5, 0.5, 1.5]
    inputs[:5, 2] = [0.5, 0.25, 0.125, 0.25, 0.5]
    values = [0x7fc12345, 0xffc23456, 0x7f812345, 0xff823456, 0x7f800000,
              0xff800000, 0, 0x80000000, 0xbf800000]
    pairs = [(a, b) for a in values for b in values]
    pairs += [(a, b) for a in (1, 0x80000001, 0x7fffff, 0x00800000, 0x7f7fffff, 0xff7fffff)
              for b in (1, 3, 0x80000101, 0x7fffff, 0x7f7fffff)]
    words = np.array(pairs, dtype="<u4").reshape(LANES, 6)
    out = wp.empty((LANES, COLUMNS), dtype=wp.float32)
    wp.launch(program, dim=LANES, inputs=[wp.array(inputs), wp.array(words), out])
    result = out.numpy().view("<u4")
    if result[1, -3] != 0xffc23456 or result[0, 6] or result[0, 7] != 0x80000000:
        raise ValueError("Warp changed binary32 NaN precedence or signed-zero semantics")
    np.savetxt(stream, np.column_stack((inputs.view("<u4"), words, result)), fmt="%u")


def main():
    """Write a pinned sample or a temporary copy for comparison."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, default=Path(__file__).with_suffix(".txt"))
    parser.add_argument("--check-overloads", action="store_true",
                        help="Trace compiler overload selection for the fixed samples")
    args = parser.parse_args()
    if wp.__version__ != "1.20.1":
        raise RuntimeError("Use warp-lang 1.20.1 for the reference")
    with wp.ScopedDevice("cpu"), args.output.open("w", encoding="ascii") as stream:
        if args.check_overloads:
            verify = runpy.run_path(str(Path(__file__).with_name("registration-check.py")))["verify"]
            verify(generate, stream, "scalar.float32", 28)
        else:
            generate(stream)


if __name__ == "__main__":
    main()
