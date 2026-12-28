"""Record Warp 1.20.1 binary64 math and independent input derivatives on CPU."""

import argparse
import hashlib
from pathlib import Path
import runpy
import struct
import sys

import numpy as np
import warp as wp
from warp._src.codegen import Adjoint
from warp._src.context import builtin_functions

LAYOUT = runpy.run_path(str(Path(__file__).with_name("double-math-layout.py")))
NAMES, LANES, SEED = LAYOUT["NAMES"], LAYOUT["LANES"], LAYOUT["SEED"]


@wp.kernel
def evaluate(data: wp.array3d[wp.float64], out: wp.array2d[wp.float64]):
    i, j = wp.tid()
    x = data[i, j, 0]
    y = data[i, j, 1]
    if j == 0:
        out[i, j] = wp.acos(x)
    elif j == 1:
        out[i, j] = wp.asin(x)
    elif j == 2:
        out[i, j] = wp.atan(x)
    elif j == 3:
        out[i, j] = wp.atan2(x, y)
    elif j == 4:
        out[i, j] = wp.cbrt(x)
    elif j == 5:
        out[i, j] = wp.cos(x)
    elif j == 6:
        out[i, j] = wp.cosh(x)
    elif j == 7:
        out[i, j] = wp.erf(x)
    elif j == 8:
        out[i, j] = wp.erfc(x)
    elif j == 9:
        out[i, j] = wp.erfcinv(x)
    elif j == 10:
        out[i, j] = wp.erfinv(x)
    elif j == 11:
        out[i, j] = wp.exp(x)
    elif j == 12:
        out[i, j] = wp.log(x)
    elif j == 13:
        out[i, j] = wp.log10(x)
    elif j == 14:
        out[i, j] = wp.log2(x)
    elif j == 15:
        out[i, j] = wp.pow(x, y)
    elif j == 16:
        out[i, j] = wp.sin(x)
    elif j == 17:
        out[i, j] = wp.sinh(x)
    elif j == 18:
        out[i, j] = wp.tan(x)
    elif j == 19:
        out[i, j] = wp.tanh(x)


def inputs(lanes, seed):
    """Exercise both inverse-function branches, exact endpoints and the entire exponent range."""
    rng = np.random.default_rng(seed)
    table = rng.uniform([-1.25, -3., -9.], [2.25, 3., 9.], (lanes, 3))
    table[::9, 0] *= 400
    table[1::7, 1] = np.rint(table[1::7, 1])
    words = table.view("<u8")
    # Place exceptional encodings in both argument positions. Retain different NaN payloads.
    special = [0, 1, 2, 0xfffffffffffff, 0x10000000000000, 0x3fe0000000000000,
               0x3fefffffffffffff, 0x3ff0000000000000, 0x3ff0000000000001,
               0x4000000000000000, 0x7fefffffffffffff, 0x7ff0000000000000,
               0x7ff8123456789abc, 0x7ff0000000000001]
    signed = np.array(special + [v | 1 << 63 for v in special], dtype="<u8")
    pairs = len(signed) ** 2
    words[:pairs, 0] = np.repeat(signed, len(signed))
    words[:pairs, 1] = np.tile(signed, len(signed))
    # Interleave all signed exponent fields with random full-width mantissas.
    field = np.arange(4096, dtype="<u8")
    for col in (0, 1):
        words[pairs:pairs + 4096, col] = ((rng.permutation(field) << 52) |
                                           rng.integers(0, 1 << 52, 4096, dtype="<u8"))
    boundary = np.exp(-2.) * 2
    pivots = np.array([boundary, 1 - boundary, 2 - boundary, 2 * np.exp(-32.),
                       2 * np.finfo(np.float64).tiny, 0.5, 1., 2., 709.782712893384,
                       745.1332191019411, np.pi / 2, np.pi, np.pi * 2, 2.**-537, 2.**511])
    around = np.stack((np.nextafter(pivots, 0), pivots, np.nextafter(pivots, np.inf)), axis=1).ravel()
    start = pairs + 4096
    table[start:start + 2 * len(around), 0] = np.concatenate((around, -around))
    table[::97, 2] = 0.
    table[1::101, 2] = -0.
    table[2::107, 2] = -1.25
    assert len(np.unique(words[:, 0] >> 52)) == 4096
    return table


def launch(table):
    """Separate leaves for every scalar, with a custom cotangent for each row."""
    shape = (len(table), len(NAMES))
    values = wp.array(np.repeat(table[:, None, :2], len(NAMES), axis=1), requires_grad=True)
    result = wp.empty(shape, dtype=wp.float64, requires_grad=True)
    seed = wp.array(np.repeat(table[:, 2:3], len(NAMES), axis=1))
    with wp.Tape() as tape:
        wp.launch(evaluate, dim=shape, inputs=[values], outputs=[result])
    tape.backward(grads={result: seed})
    return np.concatenate((result.numpy()[:, :, None], values.grad.numpy()), axis=2)


def resolve():
    """Observe concrete overload identity and order without patching Warp's function table."""
    hits = []

    def trace(frame, event, op):
        if (event == "return" and frame.f_code is Adjoint.resolve_func.__code__
                and op and op.key in NAMES):
            candidates = builtin_functions[op.key].overloads
            hits.append((op.key, next(i for i, item in enumerate(candidates) if item is op)))

    previous = sys.getprofile()
    try:
        sys.setprofile(trace)
        wp.load_module(module=evaluate.module, device="cpu")
    finally:
        sys.setprofile(previous)
    expected = [(name, 3) for name in NAMES]
    if hits not in (expected, expected * 2):
        raise ValueError(f"Unexpected binary64 registrations {hits}")
    for name, ordinal in expected:
        print(f"PARALLIX_DOUBLE_OPERATOR,{name},{ordinal},float64")


def main():
    """Stream bounded batches so million-row tests do not need a full Tape in memory."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("fixture", type=Path)
    parser.add_argument("--lanes", type=int, default=LANES)
    parser.add_argument("--seed", type=int, default=SEED)
    args = parser.parse_args()
    if wp.__version__ != "1.20.1" or sys.byteorder != "little":
        parser.error("Requires little-endian Warp 1.20.1")
    if not 5000 <= args.lanes <= 1_000_000 or not 0 <= args.seed < 2**32:
        parser.error("Expected 5000..1000000 lanes and a u32 seed")
    wp.config.cache_kernels = False
    wp.config.quiet = True
    table = inputs(args.lanes, args.seed)
    with wp.ScopedDevice("cpu"), args.fixture.open("wb") as stream:
        resolve()
        stream.write(struct.pack("<8sIIII", b"WPMATH64", args.seed, args.lanes, len(NAMES), 3))
        table.tofile(stream)
        for start in range(0, args.lanes, 8192):
            launch(table[start:start + 8192]).tofile(stream)
    with args.fixture.open("rb") as stream:
        digest = hashlib.file_digest(stream, "sha256").hexdigest()
    print(f"PARALLIX_DOUBLE_FIXTURE,{args.seed},{args.lanes},{digest}", flush=True)
    expected = LAYOUT["DIGESTS"].get((args.lanes, args.seed))
    if expected and digest != expected:
        raise ValueError(f"Warp binary64 reference changed, expected {expected}")


if __name__ == "__main__":
    main()
