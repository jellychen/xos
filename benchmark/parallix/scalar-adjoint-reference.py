"""Compare each scalar f32 output and its three independently seeded input derivatives."""

import argparse
import hashlib
from pathlib import Path
import runpy
import struct
import sys

import numpy as np
import warp as wp

HERE = Path(__file__).resolve().parent
NAMES = ("add sub mul div mod neg pos abs acos asin atan atan2 cbrt clamp copysign cos cosh degrees "
         "erf erfc erfcinv erfinv exp lerp log log10 log2 max min pow radians sin sinh smoothstep "
         "sqrt tan tanh value").split()
LAYOUT = runpy.run_path(str(HERE / "scalar-adjoint-layout.py"))
DEFAULT, FIXED, EDGE_SEED = LAYOUT["SEED"], LAYOUT["LANES"], LAYOUT["EDGE_SEED"]
POLAR_SEED = LAYOUT["POLAR_SEED"]
DIGESTS = LAYOUT["DIGESTS"]
if NAMES != [row["symbol"][5:] for row in LAYOUT["manifest"]()]:
    raise ValueError("Scalar program does not match the pinned operator order")


def inputs(lanes, seed):
    """Use full mantissas, both signs of zero, tied bounds, endpoints and near cancellations."""
    rng = np.random.default_rng(seed)
    rows = rng.uniform([-1, 0.125, -0.875, -9], [1, 3, 0.875, 9], (lanes, 4)).astype("<f4")
    rows[::5, 0] *= np.float32(7.0)
    rows[::11, 1] = np.abs(rows[::11, 0]) + np.float32(0.25)
    rows[1::7, 0] = rows[1::7, 1]
    rows[2::7, 0] = rows[2::7, 2]
    rows[:, 2] = np.abs(rows[:, 2])
    rows[:12] = [[0, 1, 0.25, 3], [-0., 2, 0.5, -3], [1, 1, 0.5, -0.125], [-1, 1, 0.25, 1],
                 [0.25, 0.5, 0.25, -0.375], [0.5, 0.5, 0.25, 7], [0.5, 2, 0.25, -5.5],
                 [0.5, 0.25, 0.75, 2], [-0.5, 2, 0.625, -0.625], [0.75, 0.5, 0.75, 4],
                 [0.99999994, 1.00000012, 0.99999994, -2.25], [-0.99999994, 2, 0.125, 6.75]]
    rows[rows[:, 3] == 0, 3] = 1
    return rows


def boundaries():
    """Include every exponent, real power singularities and both sides of quadrant boundaries."""
    rng = np.random.default_rng(EDGE_SEED)
    rows = inputs(FIXED, EDGE_SEED)
    words = rows.view("<u4")
    # Each exponent field, including exponent 255, occurs with both signs.
    exp = np.arange(512, dtype="<u4") << 23
    words[:, 0] = np.resize(exp, FIXED) | rng.integers(0, 1 << 23, FIXED, dtype="<u4")
    exceptional = [0, 1, 0x007fffff, 0x00800000, 0x3f000000, 0x3f7fffff, 0x3f800000,
                   0x3f800001, 0x40000000, 0x40400000, 0x4b7fffff, 0x4b800000,
                   0x7f7fffff, 0x7f800000, 0x7fc12345, 0x7f823456]
    signed = np.array(exceptional + [x | 0x80000000 for x in exceptional], dtype="<u4")
    pairs = len(signed)**2
    words[:pairs, 0] = np.repeat(signed, len(signed))
    words[:pairs, 1] = np.tile(signed, len(signed))
    words[:pairs, 2] = np.resize(signed, pairs)
    # Adjacent binary32 encodings around the two reduction paths, round-to-zero
    # thresholds and quadrant changes, including large multiples of pi/2.
    pivots = np.array([2**-13, 0.25, 0.5, 0.75, 1, 2, 9, 10.5, 88.722839, 89.415985,
                       103.97208, 8192] + [np.pi * (2**e) / 2 for e in range(-1, 128)], dtype="<f4")
    vicinity = np.column_stack((np.nextafter(pivots, 0, dtype="<f4"), pivots,
                                np.nextafter(pivots, np.inf, dtype="<f4"))).ravel()
    rows[pairs:pairs + 2 * len(vicinity), 0] = np.concatenate((vicinity, -vicinity))
    assert len(np.unique(words[:, 0] >> 23)) == 512
    return rows


def polar():
    """Probe atan2 ratio ties independently of the ordinary scalar fixtures."""
    rows = inputs(FIXED, POLAR_SEED)
    rng = np.random.default_rng(POLAR_SEED)
    # t = (2*k+1)*2^-150 lies midway between two binary32 subnormals.
    # Multiplying both coordinates by 2^e keeps each input representable.
    k = rng.integers(0, 2**23, 1024)
    k[:8] = [0, 1, 2, 3, 2**21 - 1, 2**22 - 1, 2**23 - 2, 2**23 - 1]
    powers = rng.integers(1, 128, len(k))
    y = np.ldexp((2 * k + 1).astype("<f4"), powers - 150)
    y[1::2] *= -1
    rows[:3072, 0] = np.column_stack((np.nextafter(y, 0, dtype="<f4"), y,
                                      np.nextafter(y, y * 2, dtype="<f4"))).ravel()
    rows[:3072, 1] = np.repeat(np.ldexp(1.0, powers), 3)
    # Stress the branch between the two octants on either side of the
    # diagonal, with the same exponent for both absolute coordinates.
    words = rows[3072:, :2].view("<u4")
    exp = rng.integers(0, 255, (len(words), 1), dtype="<u4")
    words[:] = (exp << 23) | rng.integers(0, 1 << 23, words.shape, dtype="<u4")
    words[1::2, 0] |= 0x80000000
    words[2::4, 1] |= 0x80000000
    words[3::4, 1] |= 0x80000000
    return rows


def generic_program(builtins):
    """Pin the otherwise shadowed overloads without changing Warp's dispatch table."""
    ops = tuple(builtins[name].overloads[LAYOUT["generic_ordinal"](name)] for name in NAMES)

    @wp.kernel(module="unique")
    def run(inputs: wp.array3d[wp.float32], out: wp.array2d[wp.float32]):
        i, j = wp.tid()
        x = inputs[i, j, 0]
        y = inputs[i, j, 1]
        t = inputs[i, j, 2]
        if j == 0:
            out[i, j] = wp.static(ops[0])(x, y)  # add
        elif j == 1:
            out[i, j] = wp.static(ops[1])(x, y)  # sub
        elif j == 2:
            out[i, j] = wp.static(ops[2])(x, y)  # mul
        elif j == 3:
            out[i, j] = wp.static(ops[3])(x, y)  # div
        elif j == 4:
            out[i, j] = wp.static(ops[4])(x, y)  # mod
        elif j == 5:
            out[i, j] = wp.static(ops[5])(x)  # neg
        elif j == 6:
            out[i, j] = wp.static(ops[6])(x)  # pos
        elif j == 7:
            out[i, j] = wp.static(ops[7])(x)  # abs
        elif j == 8:
            out[i, j] = wp.static(ops[8])(x)  # acos
        elif j == 9:
            out[i, j] = wp.static(ops[9])(x)  # asin
        elif j == 10:
            out[i, j] = wp.static(ops[10])(x)  # atan
        elif j == 11:
            out[i, j] = wp.static(ops[11])(x, y)  # atan2
        elif j == 12:
            out[i, j] = wp.static(ops[12])(x)  # cbrt
        elif j == 13:
            out[i, j] = wp.static(ops[13])(x, t, y)  # clamp
        elif j == 14:
            out[i, j] = wp.static(ops[14])(y, x)  # copysign
        elif j == 15:
            out[i, j] = wp.static(ops[15])(x)  # cos
        elif j == 16:
            out[i, j] = wp.static(ops[16])(x)  # cosh
        elif j == 17:
            out[i, j] = wp.static(ops[17])(x)  # degrees
        elif j == 18:
            out[i, j] = wp.static(ops[18])(x)  # erf
        elif j == 19:
            out[i, j] = wp.static(ops[19])(x)  # erfc
        elif j == 20:
            out[i, j] = wp.static(ops[20])(t)  # erfcinv
        elif j == 21:
            out[i, j] = wp.static(ops[21])(t)  # erfinv
        elif j == 22:
            out[i, j] = wp.static(ops[22])(x)  # exp
        elif j == 23:
            out[i, j] = wp.static(ops[23])(x, y, t)  # lerp
        elif j == 24:
            out[i, j] = wp.static(ops[24])(y)  # log
        elif j == 25:
            out[i, j] = wp.static(ops[25])(y)  # log10
        elif j == 26:
            out[i, j] = wp.static(ops[26])(y)  # log2
        elif j == 27:
            out[i, j] = wp.static(ops[27])(x, y)  # max
        elif j == 28:
            out[i, j] = wp.static(ops[28])(x, y)  # min
        elif j == 29:
            out[i, j] = wp.static(ops[29])(y, x)  # pow
        elif j == 30:
            out[i, j] = wp.static(ops[30])(x)  # radians
        elif j == 31:
            out[i, j] = wp.static(ops[31])(x)  # sin
        elif j == 32:
            out[i, j] = wp.static(ops[32])(x)  # sinh
        elif j == 33:
            out[i, j] = wp.static(ops[33])(t, y, x)  # smoothstep
        elif j == 34:
            out[i, j] = wp.static(ops[34])(y)  # sqrt
        elif j == 35:
            out[i, j] = wp.static(ops[35])(x)  # tan
        elif j == 36:
            out[i, j] = wp.static(ops[36])(x)  # tanh
        elif j == 37:
            out[i, j] = wp.static(ops[37])(x)  # value

    return run


def generate(args):
    """Check actual compiler resolution, then run a Tape with disjoint scalar leaves."""
    from warp._src.codegen import Adjoint
    from warp._src.context import builtin_functions

    selected = set()
    resolve = Adjoint.resolve_func.__code__

    def capture(frame, event, value):
        if event == "return" and frame.f_code is resolve and value and value.key in NAMES:
            overloads = builtin_functions[value.key].overloads
            selected.add((value.key, next(i for i, op in enumerate(overloads) if op is value)))

    # Each thread enters exactly one scalar branch. Independent leaf storage
    # prevents a zero cotangent in a different branch from masking a bug.
    kernel = (generic_program(builtin_functions) if args.generic else
              runpy.run_path(str(HERE / "float16-reference.py"))["reverse"](wp.float32))
    if args.edges:
        table = boundaries()
    elif args.polar:
        table = polar()
    else:
        table = inputs(args.lanes, args.seed)
    # Emit all input words first so a replay can bind an arbitrary slice.
    # Only one batch of Warp adjoints is live at a time.
    with args.path.open("wb") as stream:
        stream.write(struct.pack("<8sIIII", b"WPF32AD1", args.seed, args.lanes, len(NAMES), 4))
        stream.write(table.tobytes())
        for start in range(0, args.lanes, 8192):
            values = evaluate(kernel, table[start:start + 8192], capture if not start else None)
            if args.words:
                np.savetxt(args.words, values.view("<u4").reshape(args.lanes, -1), fmt="%u")
            stream.write(values.astype("<f4", copy=False).tobytes())
    required = {(name, LAYOUT["generic_ordinal"](name) if args.generic else 2) for name in NAMES}
    if required != selected:
        raise ValueError(f"Changed scalar selections {sorted(required ^ selected)}")
    print("Confirmed", sorted(selected))
    with args.path.open("rb") as stream:
        digest = hashlib.file_digest(stream, "sha256").hexdigest()
    expected = DIGESTS.get((args.lanes, args.seed))
    if expected and digest != expected:
        raise ValueError(f"Changed Warp scalar fixture {digest}, expected {expected}")
    if args.generic:
        for name in NAMES:
            print(f"PARALLIX_GENERIC_TAPE,{name},{LAYOUT['generic_ordinal'](name)},float32")
        print(f"PARALLIX_GENERIC_FIXTURE,{args.seed},{args.lanes},{digest}")
    print(f"PARALLIX_FIXTURE,{args.path.stat().st_size},{digest}", flush=True)


def evaluate(kernel, table, capture):
    """Give each Warp launch independent inputs, seeds, and gradient storage."""
    shape = (len(table), len(NAMES))
    raw = wp.array(np.repeat(table[:, None, :3], len(NAMES), axis=1), requires_grad=True)
    result = wp.empty(shape, dtype=wp.float32, requires_grad=True)
    weights = wp.array(np.repeat(table[:, 3:4], len(NAMES), axis=1))
    previous = sys.getprofile()
    cache = wp.config.cache_kernels
    try:
        if capture:
            wp.config.cache_kernels = False
            sys.setprofile(capture)
        with wp.Tape() as tape:
            wp.launch(kernel, dim=shape, inputs=[raw], outputs=[result])
        tape.backward(grads={result: weights})
    finally:
        wp.config.cache_kernels = cache
        if capture:
            sys.setprofile(previous)
    return np.concatenate((result.numpy()[:, :, None], raw.grad.numpy()), axis=2)


def main():
    """Generate the selected f32 value and derivative reference on Warp CPU."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("path", type=Path)
    parser.add_argument("--lanes", type=int, default=FIXED)
    parser.add_argument("--seed", type=int, default=DEFAULT)
    parser.add_argument("--words", type=Path)
    parser.add_argument("--generic", action="store_true",
                        help="Pin the generic registrations and check every actual compiler selection")
    special = parser.add_mutually_exclusive_group()
    special.add_argument("--edges", action="store_true",
                         help="Run a separate 4097-row fixture spanning all binary32 exponents")
    special.add_argument("--polar", action="store_true",
                         help="Probe subnormal ratio midpoints, their neighbors and all quadrants")
    args = parser.parse_args()
    if (args.edges or args.polar) and (args.lanes, args.seed) != (4097, 735219):
        parser.error("Use --edges or --polar without a custom seed or lane count")
    if not 12 <= args.lanes <= 1_000_000 or not 0 <= args.seed < 2**32:
        parser.error("Expected 12..1000000 lanes and a u32 seed")
    if args.edges:
        args.seed = EDGE_SEED
    elif args.polar:
        args.seed = POLAR_SEED
    elif args.lanes == FIXED and args.seed in (EDGE_SEED, POLAR_SEED):
        parser.error("This fixed seed is reserved for --edges or --polar")
    if args.words and args.words.resolve() == args.path.resolve():
        parser.error("Use distinct binary and text paths")
    if args.words and args.lanes != FIXED:
        parser.error("Raw text output requires the fixed row count")
    if wp.__version__ != "1.20.1" or sys.byteorder != "little":
        raise RuntimeError("Requires little-endian Warp 1.20.1")
    with wp.ScopedDevice("cpu"):
        generate(args)


if __name__ == "__main__":
    main()

