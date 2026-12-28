"""Run typed scalar kernels and compare packed results against NVIDIA Warp CPU."""

import argparse
from pathlib import Path
import runpy
import secrets
import struct

import numpy as np
import warp as wp


binary_output = runpy.run_path(str(Path(__file__).with_name("reference-output.py")))["binary_output"]
Transitions = runpy.run_path(str(Path(__file__).with_name("program-coverage.py")))["Transitions"]
STEPS = 32
BATCH = 8192
TYPES = ("float16", "bfloat16")
LANES = 37
COLUMNS = 51
DIFFERENTIABLE = (0, 1, 2, 3, 5, 6, 7, 8, 9, 10, 11, 12, 13, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 27, 28, 29, 30, 31, 32, 34, 35, 39, 40, 41, 42, 44, 45, 47)


def program(dtype):
    """Retain the original operand type at every intermediate operation."""

    @wp.kernel(enable_backward=False)
    def run(inputs: wp.array2d[wp.float32], raw: wp.array[wp.uint16],
            out: wp.array2d[dtype]):
        i = wp.tid()
        x = dtype(inputs[i, 0])
        y = dtype(inputs[i, 1])
        t = dtype(inputs[i, 2])
        e = wp.cast(raw[i], dtype)
        out[i, 0] = x + y
        out[i, 1] = x - y
        out[i, 2] = x * y
        out[i, 3] = x / y
        out[i, 4] = x // y
        out[i, 5] = x % y
        out[i, 6] = -x
        out[i, 7] = +x
        out[i, 8] = wp.abs(x)
        out[i, 9] = wp.acos(x)
        out[i, 10] = wp.asin(x)
        out[i, 11] = wp.atan(x)
        out[i, 12] = wp.atan2(x, y)
        out[i, 13] = wp.cbrt(x)
        out[i, 14] = wp.ceil(x)
        out[i, 15] = wp.clamp(x, t, y)
        out[i, 16] = wp.copysign(y, x)
        out[i, 17] = wp.cos(x)
        out[i, 18] = wp.cosh(x)
        out[i, 19] = wp.degrees(x)
        out[i, 20] = wp.erf(x)
        out[i, 21] = wp.erfc(x)
        out[i, 22] = wp.erfcinv(t)
        out[i, 23] = wp.erfinv(t)
        out[i, 24] = wp.exp(x)
        out[i, 25] = wp.floor(x)
        out[i, 26] = wp.frac(x)
        out[i, 27] = wp.lerp(x, y, t)
        out[i, 28] = wp.log(y)
        out[i, 29] = wp.log10(y)
        out[i, 30] = wp.log2(y)
        out[i, 31] = wp.max(x, y)
        out[i, 32] = wp.min(x, y)
        out[i, 33] = wp.nonzero(x)
        out[i, 34] = wp.pow(y, x)
        out[i, 35] = wp.radians(x)
        out[i, 36] = wp.rint(x)
        out[i, 37] = wp.round(x)
        out[i, 38] = wp.sign(x)
        out[i, 39] = wp.sin(x)
        out[i, 40] = wp.sinh(x)
        out[i, 41] = wp.smoothstep(t, y, x)
        out[i, 42] = wp.sqrt(y)
        out[i, 43] = wp.step(x)
        out[i, 44] = wp.tan(x)
        out[i, 45] = wp.tanh(x)
        out[i, 46] = wp.trunc(x)
        out[i, 47] = wp.value(x)
        out[i, 48] = dtype(wp.isfinite(e))
        out[i, 49] = dtype(wp.isinf(e))
        out[i, 50] = dtype(wp.isnan(e))

    return run


def reverse(dtype):
    """Keep independent leaves per operation so a zero seed times an infinite slope cannot leak."""

    @wp.kernel
    def run(inputs: wp.array3d[wp.float32], out: wp.array2d[wp.float32]):
        i, j = wp.tid()
        x = dtype(inputs[i, j, 0])
        y = dtype(inputs[i, j, 1])
        t = dtype(inputs[i, j, 2])
        if j == 0:
            out[i, j] = wp.float32(x + y)
        elif j == 1:
            out[i, j] = wp.float32(x - y)
        elif j == 2:
            out[i, j] = wp.float32(x * y)
        elif j == 3:
            out[i, j] = wp.float32(x / y)
        elif j == 4:
            out[i, j] = wp.float32(x % y)
        elif j == 5:
            out[i, j] = wp.float32(-x)
        elif j == 6:
            out[i, j] = wp.float32(+x)
        elif j == 7:
            out[i, j] = wp.float32(wp.abs(x))
        elif j == 8:
            out[i, j] = wp.float32(wp.acos(x))
        elif j == 9:
            out[i, j] = wp.float32(wp.asin(x))
        elif j == 10:
            out[i, j] = wp.float32(wp.atan(x))
        elif j == 11:
            out[i, j] = wp.float32(wp.atan2(x, y))
        elif j == 12:
            out[i, j] = wp.float32(wp.cbrt(x))
        elif j == 13:
            out[i, j] = wp.float32(wp.clamp(x, t, y))
        elif j == 14:
            out[i, j] = wp.float32(wp.copysign(y, x))
        elif j == 15:
            out[i, j] = wp.float32(wp.cos(x))
        elif j == 16:
            out[i, j] = wp.float32(wp.cosh(x))
        elif j == 17:
            out[i, j] = wp.float32(wp.degrees(x))
        elif j == 18:
            out[i, j] = wp.float32(wp.erf(x))
        elif j == 19:
            out[i, j] = wp.float32(wp.erfc(x))
        elif j == 20:
            out[i, j] = wp.float32(wp.erfcinv(t))
        elif j == 21:
            out[i, j] = wp.float32(wp.erfinv(t))
        elif j == 22:
            out[i, j] = wp.float32(wp.exp(x))
        elif j == 23:
            out[i, j] = wp.float32(wp.lerp(x, y, t))
        elif j == 24:
            out[i, j] = wp.float32(wp.log(y))
        elif j == 25:
            out[i, j] = wp.float32(wp.log10(y))
        elif j == 26:
            out[i, j] = wp.float32(wp.log2(y))
        elif j == 27:
            out[i, j] = wp.float32(wp.max(x, y))
        elif j == 28:
            out[i, j] = wp.float32(wp.min(x, y))
        elif j == 29:
            out[i, j] = wp.float32(wp.pow(y, x))
        elif j == 30:
            out[i, j] = wp.float32(wp.radians(x))
        elif j == 31:
            out[i, j] = wp.float32(wp.sin(x))
        elif j == 32:
            out[i, j] = wp.float32(wp.sinh(x))
        elif j == 33:
            out[i, j] = wp.float32(wp.smoothstep(t, y, x))
        elif j == 34:
            out[i, j] = wp.float32(wp.sqrt(y))
        elif j == 35:
            out[i, j] = wp.float32(wp.tan(x))
        elif j == 36:
            out[i, j] = wp.float32(wp.tanh(x))
        elif j == 37:
            out[i, j] = wp.float32(wp.value(x))

    return run


def slopes(kernel, inputs, seeds, expected, kind):
    """Seed one widened expression per leaf tuple and return its three binary32 partials."""
    count = len(DIFFERENTIABLE)
    data = np.repeat(inputs[:, None, :], count, axis=1)
    raw = wp.array(data, requires_grad=True)
    output = wp.empty((LANES, count), dtype=wp.float32, requires_grad=True)
    with wp.Tape() as tape:
        wp.launch(kernel, dim=(LANES, count), inputs=[raw], outputs=[output])
    tape.backward(grads={output: wp.array(np.repeat(seeds[:, None], count, axis=1))})
    bits = expected[:, DIFFERENTIABLE].copy()
    if kind == "float16":
        widened = bits.view("<f2").astype("<f4").view("<u4")
    else:
        widened = bits.astype("<u4") << 16
    if not np.array_equal(widened, output.numpy().view("<u4")):
        raise ValueError("Warp forward results differ between scalar and gradient kernels")
    return raw.grad.numpy().reshape(LANES, -1).view("<u4")


def generate(stream):
    """Separate full-range classification from finite arithmetic and restricted domains."""
    rng = np.random.default_rng(981326783)
    programs = [program(getattr(wp, name)) for name in TYPES]
    reverse_programs = [reverse(getattr(wp, name)) for name in TYPES]
    seeds = np.random.default_rng(71513891).uniform(-2, 2, LANES).astype("<f4")
    inputs = rng.uniform([-3, 1.125, 0.03125], [3, 3, 0.96875], (LANES, 3)).astype("<f4")
    inputs[:12, 0] = [-0., 0., -0.5, 0.5, 1.5, 2.5, -2.5, 1, -1, 0.25, -0.75, -2]
    inputs[:5, 1] = [2, 1, 0.5, 0.5, 1.5]
    inputs[:5, 2] = [0.5, 0.25, 0.125, 0.25, 0.5]
    for name, kernel, adjoint in zip(TYPES, programs, reverse_programs):
        dtype = getattr(wp, name)
        inf = 0x7c00 if name == "float16" else 0x7f80
        raw = rng.integers(0, 65536, LANES, dtype="<u2")
        raw[:10] = [0, 32768, 1, 32769, inf - 1, inf, inf + 1, inf + 68, inf | 32768, 65535]
        out = wp.empty((LANES, COLUMNS), dtype=dtype)
        wp.launch(kernel, dim=LANES, inputs=[wp.array(inputs), wp.array(raw), out])
        expected = out.view(wp.uint16).numpy()
        if expected[0, 7] != 32768 or expected[5, -2] == 0 or expected[6, -1] == 0:
            raise ValueError("Warp lost a sign or exceptional input")
        gradients = slopes(adjoint, inputs, seeds, expected, name)
        words = np.column_stack((inputs.view("<u4"), raw, seeds.view("<u4"), expected, gradients))
        np.savetxt(stream, words, fmt="%u")


def chain(dtype):
    """Exercise conversion, full-range remainder and a random dependent arithmetic chain."""
    infinity = 0x7c00 if dtype == wp.float16 else 0x7f80

    @wp.kernel(enable_backward=False)
    def run(start: int, seed: int, steps: int, source: wp.array[wp.uint32],
            codes: wp.array2d[wp.uint8], result: wp.array2d[wp.uint32]):
        lane = wp.tid()
        index = start + lane
        state = wp.rand_init(seed, index)
        raw = wp.cast(wp.uint16(index), dtype)
        candidate = wp.cast(source[lane], wp.float32)
        divisor = wp.randu(state)
        small = wp.cast(wp.uint16(divisor % wp.uint32(infinity)), dtype)
        result[lane, 0] = wp.uint32(wp.cast(raw, wp.uint16))
        result[lane, 1] = wp.cast(wp.float32(raw), wp.uint32)
        result[lane, 2] = wp.uint32(wp.cast(wp.abs(raw), wp.uint16))
        result[lane, 3] = wp.uint32(wp.cast(-raw, wp.uint16))
        result[lane, 4] = wp.uint32(wp.cast(dtype(candidate), wp.uint16))
        result[lane, 5] = wp.uint32(wp.cast(raw % small, wp.uint16))
        result[lane, 6] = wp.cast(candidate % wp.cast(divisor, wp.float32), wp.uint32)
        x = dtype(float(wp.randu(state) & wp.uint32(65535)) * 0.000030517578125 - 1.0)
        for step in range(steps):
            code = int(wp.randu(state) % wp.uint32(10))
            codes[lane, step] = wp.uint8(code)
            bits = wp.randu(state) ^ wp.uint32(wp.cast(x, wp.uint16))
            t = dtype(float(bits & wp.uint32(65535)) * 0.0000152587890625)
            y = t + dtype(0.5)
            if code == 0:
                x = x + y
            elif code == 1:
                x = x - y
            elif code == 2:
                x = x * y
            elif code == 3:
                x = x / y
            elif code == 4:
                x = wp.min(x, y)
            elif code == 5:
                x = wp.max(x, -y)
            elif code == 6:
                x = wp.copysign(x, t - dtype(0.5))
            elif code == 7:
                x = wp.abs(x)
            elif code == 8:
                x = wp.lerp(x, y, t)
            else:
                x = x // y
            result[lane, 7 + step] = wp.uint32(wp.cast(x, wp.uint16))

    return run


def boundary_inputs(name, count, rng):
    """Probe both signs of every finite rounding boundary and its adjacent binary32 values."""
    if name == "float16":
        # The virtual successor of 65504 is 65536 for rounding to infinity.
        values = np.arange(0x7c00, dtype="<u2").view("<f2").astype("<f4")
        next_values = np.append(values[1:], np.float32(65536))
        middle = ((values + next_values) * np.float32(0.5)).view("<u4")
    else:
        middle = np.arange(0x7f80, dtype="<u4") * 65536 + 32768
    middle = np.concatenate((middle, middle | np.uint32(0x80000000)))
    special = np.array([0, 0x80000000, 1, 0x80000001, 0x7f800000, 0xff800000,
                        0x7f800001, 0xff800001, 0x7fc00001, 0xff812345], dtype="<u4")
    cases = np.concatenate((special, middle, middle - 1, middle + 1))
    words = rng.integers(0, 2**32, size=count, dtype="<u4")
    length = min(count, len(cases))
    words[:length] = cases[:length]
    print(f"{name} source words {length} boundary and {count - length} random")
    return words


def stress(stream, count, seed):
    """Write an independent Warp trace for both formats at every lane."""
    signed = seed if seed < 2**31 else seed - 2**32
    rng = np.random.default_rng(seed)
    programs = [chain(getattr(wp, name)) for name in TYPES]
    prefixes = np.empty((len(TYPES) * count, 24), np.uint8)
    for group, (name, kernel) in enumerate(zip(TYPES, programs)):
        transitions = Transitions(10)
        histogram = np.zeros((STEPS, 10), np.int64)
        words = boundary_inputs(name, count, rng)
        for start in range(0, count, BATCH):
            size = min(BATCH, count - start)
            source = words[start:start + size]
            codes = wp.empty((size, STEPS), dtype=wp.uint8)
            out = wp.empty((size, STEPS + 7), dtype=wp.uint32)
            wp.launch(kernel, dim=size,
                      inputs=[group * 1048576 + start, signed, STEPS, wp.array(source), codes, out])
            op = codes.numpy()
            transitions.observe(op)
            first = group * count + start
            prefixes[first:first + size] = op[:, :24]
            for j in range(STEPS):
                histogram[j] += np.bincount(op[:, j], minlength=10)
            stream.write(source.tobytes())
            stream.write(out.numpy().astype("<u4", copy=False).tobytes())
        transitions.report(name, count, STEPS, count == 1_000_000)
        if count == 1_000_000 and (not histogram.all() or not transitions.quads.all()):
            raise ValueError("Incomplete 16-bit program coverage")
        print(name, "per-position frequencies", histogram.min(), histogram.max(),
              "opcode counts", *histogram.sum(axis=0))
    if len(np.unique(prefixes.view("V24"))) != len(prefixes):
        raise ValueError("Duplicate 16-bit program prefix")
    print(f"Distinct prefixes {len(prefixes)}")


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
                    verify(generate, f, "scalar16.", 102)
                else:
                    generate(f)
            return
        if not (1 <= args.stress <= 1_000_000 and args.output):
            parser.error("Use 1 to 1000000 programs per precision with an explicit output")
        seed = secrets.randbits(32) if args.seed is None else args.seed
        if not 0 <= seed < 2**32:
            parser.error("Use a uint32 seed")
        print(f"warp={wp.__version__} seed={seed} programs={args.stress} steps={STEPS}", flush=True)
        with binary_output(args.output) as f:
            f.write(struct.pack("<8sIII", b"WP1201H1", seed, args.stress, STEPS))
            stress(f, args.stress, seed)


if __name__ == "__main__":
    main()
