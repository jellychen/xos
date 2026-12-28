"""Generate distinct 16-step programs and trace every intermediate result on Warp CPU."""

import argparse
from pathlib import Path
import runpy
import secrets
import struct

import numpy as np
import warp as wp


binary_output = runpy.run_path(str(Path(__file__).with_name("reference-output.py")))["binary_output"]
Transitions = runpy.run_path(str(Path(__file__).with_name("program-coverage.py")))["Transitions"]


@wp.kernel(enable_backward=False)
def interpolation(a: wp.array[float], b: wp.array[float], t: wp.array[float], out: wp.array[float]):
    """Keep the scalar boundary probe in a real Warp CPU kernel."""
    i = wp.tid()
    out[i] = wp.lerp(a[i], b[i], t[i])


def check_interpolation():
    """Host-side wp.lerp may round differently from the compiled kernel."""
    with wp.ScopedDevice("cpu"):
        high = np.finfo(np.float32).max
        inputs = ([high, 123456.75], [-high, -123456.125], [0.5, 0.33333334])
        values = [wp.array(np.array(x, dtype=np.float32), dtype=wp.float32) for x in inputs]
        out = wp.zeros(2, dtype=wp.float32)
        wp.launch(interpolation, dim=2, inputs=[*values, out])
        if out.numpy().view(np.uint32).tolist() != [0, 0x4720c073]:
            raise ValueError("Warp CPU interpolation reference changed")


@wp.func
def evaluate(op: int, x: float, a: float, b: float, c: float):
    """Evaluate one scalar projection of a typed Warp instruction."""
    if op == 0:
        x = x + a
    elif op == 1:
        x = a - x
    elif op == 2:
        x = x * b
    elif op == 3:
        x = x / (wp.abs(c) + 0.0625)
    elif op == 4:
        x = wp.sqrt(wp.abs(x - a))
    elif op == 5:
        x = wp.min(x, a) + wp.max(x, b)
    elif op == 6:
        x = wp.lerp(x, b, c)
    elif op == 7:
        x = wp.floor(x * b) - wp.ceil(x + a)
    elif op == 8:
        x = wp.abs(x) - wp.abs(a + b)
    elif op == 9:
        x = wp.dot(wp.vec3(x, a, b), wp.vec3(c, x, a))
    elif op == 10:
        x = wp.cross(wp.vec3(a, x, c), wp.vec3(b, a, x))[0]
    elif op == 11:
        x = wp.quat_rotate(wp.quat(a, b, c, x), wp.vec3(x, c, a))[1]
    elif op == 12:
        x = (wp.quat(x, a, c, b) * wp.quat(c, b, a, x))[3]
    elif op == 13:
        x = wp.length(wp.vec3(x, b, c))
    elif op == 14:
        x = wp.transform_point(wp.transform(wp.vec3(b, a, c), wp.quat(a, c, x, b)),
                               wp.vec3(a, b, x))[2]
    elif op == 15:
        if x < a:
            x = c - x * b
        else:
            x = x * a + c
    elif op == 16:
        x = wp.dot(wp.quat(x, b, c, a), wp.quat(a, b, x, c))
    elif op == 17:
        x = wp.normalize(wp.vec3(x, a, b))[0]
    elif op == 18:
        x = wp.normalize(wp.quat(b, x, c, a))[1]
    elif op == 19:
        x = wp.quat_rotate_inv(wp.quat(a, b, x, c), wp.vec3(c, x, b))[0]
    elif op == 20:
        x = wp.determinant(wp.mat22(x, a, b, c))
    elif op == 21:
        x = (wp.mat22(x, a, b, c) * wp.vec2(b, c))[0]
    elif op == 22:
        x = wp.copysign(x + b, a)
    elif op == 23:
        x = wp.smoothstep(-2.0, 2.0, x + a)
    elif op == 24:
        x = wp.round(x + c)
    elif op == 25:
        x = wp.rint(x - a)
    elif op == 26:
        x = wp.frac(x * c)
    elif op == 27:
        x = wp.trunc(x - a) * b
    elif op == 28:
        x = wp.step(x + a) + wp.sign(x - b)
    elif op == 29:
        x = wp.norm_l1(wp.vec3(x, a, b))
    elif op == 30:
        x = wp.length_sq(wp.vec3(x, c, b))
    elif op == 31:
        x = wp.transform_inverse(wp.transform(wp.vec3(x, b, a), wp.quat(b, a, c, x)))[1]
    elif op == 32:
        x = wp.norm_huber(wp.vec3(a, x, b))
    elif op == 33:
        x = wp.norm_pseudo_huber(wp.vec3(a, x, c), 2.0)
    elif op == 34:
        x = wp.smooth_normalize(wp.vec3(a, x, b), 2.0)[1]
    elif op == 35:
        x = wp.min(wp.vec3(x, a, c)) - wp.max(wp.vec3(x, b, c))
    elif op == 36:
        x = float(wp.argmin(wp.vec3(x, a, b))) - float(wp.argmax(wp.vec3(a, x, c)))
    elif op == 37:
        x = wp.trace(wp.outer(wp.vec3(a, b, x), wp.vec3(x, c, a)))
    elif op == 38:
        x = wp.transpose(wp.mat22(a, b, x, c))[0, 1] + c
    elif op == 39:
        x = wp.cw_mul(wp.vec3(a, x, c), wp.vec3(x, b, a))[1]
    elif op == 40:
        x = wp.quat_to_matrix(wp.quat(a, x, c, b))[2, 1]
    elif op == 41:
        x = wp.transform_multiply(wp.transform(wp.vec3(c, x, b), wp.quat(a, b, x, c)),
                                  wp.transform(wp.vec3(x, a, b), wp.quat(c, x, b, a)))[1]
    elif op == 42:
        x = wp.velocity_at_point(wp.spatial_vector(x, b, a, b, x, c), wp.vec3(a, c, x))[1]
    elif op == 43:
        x = wp.spatial_cross(wp.spatial_vector(a, x, b, x, b, c),
                             wp.spatial_vector(x, c, a, a, x, b))[5]
    elif op == 44:
        x = wp.spatial_cross_dual(wp.spatial_vector(c, b, x, x, a, b),
                                  wp.spatial_vector(x, c, b, a, x, b))[0]
    elif op == 45:
        x = wp.spatial_dot(wp.spatial_vector(a, x, b, c, x, a), wp.spatial_vector(x, b, x, b, c, a))
    elif op == 46:
        x = wp.transform_vector(wp.transform(wp.vec3(c, b, x), wp.quat(b, x, c, a)),
                                wp.vec3(x, a, c))[0]
    else:
        x = wp.trace(wp.diag(wp.vec3(x, b, a)))
    return x


@wp.kernel(enable_backward=False)
def programs(inputs: wp.array2d[float], trace: wp.array2d[float], steps: int):
    """Feed each result into the next instruction while varying the other operands."""
    i = wp.tid()
    x = inputs[i, 0]
    for j in range(steps):
        k = 1 + j * 4
        op = int(inputs[i, k])
        a = inputs[i, k + 1]
        b = inputs[i, k + 2]
        c = inputs[i, k + 3]
        x = evaluate(op, x, a, b, c)
        # Observe the raw result before bounding the input of the next step.
        trace[i, j] = x
        x = wp.clamp(x, -16.0, 16.0)


def operands(rng, size):
    """Mix continuous samples, powers of two, cancellation cases and signed zeros."""
    values = rng.uniform(-2, 2, size).astype(np.float32)
    selector = rng.integers(0, 16, size, dtype=np.uint8)
    wide = selector < 4
    values[wide] = np.ldexp(values[wide], rng.integers(-12, 7, wide.sum()))
    edges = selector == 4
    values[edges] = rng.choice(np.array([-0., 0., 1., -1., 0.5, -0.5, 2., -2.], np.float32),
                               edges.sum())
    return values


def generate(output, count, seed, operators):
    """Sample opcode words without replacement and stream bounded batches for replay."""
    rng = np.random.Generator(np.random.PCG64(seed))
    codes = rng.bit_generator.random_raw(count)
    # Resample even the rare collision so different inputs never inflate program count.
    while True:
        _, keep = np.unique(codes, return_index=True)
        if len(keep) == count:
            break
        duplicate = np.ones(count, dtype=bool)
        duplicate[keep] = False
        codes[duplicate] = rng.bit_generator.random_raw(duplicate.sum())
    # The distinct low nibbles suffice to guarantee unique sequences. An independent
    # random bit per position selects the extended instruction set in 32-op runs.
    extra = np.random.Generator(np.random.PCG64(np.random.SeedSequence([seed, operators])))
    steps = 16
    print(f"warp={wp.__version__} seed={seed} distinct={count} steps={steps} operators={operators}", flush=True)
    transitions = Transitions(operators)
    histogram = np.zeros((steps, operators), np.int64)
    with binary_output(output) as f, wp.ScopedDevice("cpu"):
        f.write(struct.pack("<8sIII", b"WP1201C1", seed, count, steps))
        for first in range(0, count, 32768):
            batch = codes[first:first + 32768]
            size = len(batch)
            inputs = np.empty((size, 1 + steps * 4), np.float32)
            inputs[:, 0] = operands(rng, size)
            op = ((batch[:, None] >> (4 * np.arange(steps, dtype=np.uint64))) & 15).astype(np.uint8)
            if operators == 32:
                op += 16 * extra.integers(0, 2, op.shape, dtype=np.uint8)
            transitions.observe(op)
            inputs[:, 1::4] = op
            for j in range(steps):
                histogram[j] += np.bincount(op[:, j].astype(int), minlength=operators)
            for offset in (2, 3, 4):
                inputs[:, offset::4] = operands(rng, (size, steps))
            trace = wp.empty((size, steps), dtype=wp.float32)
            wp.launch(programs, dim=size, inputs=[wp.array(inputs, dtype=wp.float32), trace, steps])
            result = trace.numpy()
            if not np.isfinite(result).all():
                raise ValueError(f"Nonfinite Warp trace at batch {first}")
            f.write(inputs.astype("<f4", copy=False).tobytes())
            f.write(result.astype("<f4", copy=False).tobytes())
    if count == 1_000_000 and not histogram.all():
        raise ValueError("Missing operator at one or more positions")
    transitions.report("combo", count, steps, count == 1_000_000)
    print(f"Per-position frequencies {histogram.min()}..{histogram.max()}")
    print("Opcode counts", *histogram.sum(axis=0))


@wp.func
def coordinate(word: wp.uint32):
    """Fold all bits of a sample into a bounded, exactly representable input."""
    bits = word ^ (word >> wp.uint32(10)) ^ (word >> wp.uint32(20))
    return float(bits & wp.uint32(65535)) * 0.00006103515625 - 2.0


@wp.kernel(enable_backward=False)
def feedback(bank: wp.array[wp.uint32], start: int, seed: int, steps: int,
             opcodes: wp.array2d[wp.uint8], trace: wp.array2d[float]):
    """Mix real producer words and delayed results in a four-register program."""
    i = wp.tid()
    lane = start + i
    state = wp.rand_init(seed, lane)
    size = wp.uint32(bank.shape[0])
    x = coordinate(bank[lane % bank.shape[0]])
    previous = coordinate(bank[wp.randu(state) % size])
    older = coordinate(bank[wp.randu(state) % size])
    delayed = coordinate(bank[wp.randu(state) % size])
    for j in range(steps):
        op = int(wp.randu(state) % wp.uint32(48))
        a = coordinate(bank[wp.randu(state) % size])
        b = previous + coordinate(bank[wp.randu(state) % size])
        if (wp.randu(state) & wp.uint32(1)) == wp.uint32(0):
            c = older - delayed
        else:
            c = older + delayed
        y = evaluate(op, x, a, b, c)
        trace[i, j] = y
        opcodes[i, j] = wp.uint8(op)
        delayed = older
        older = previous
        previous = x
        x = wp.clamp(y, -16.0, 16.0)


def generate_feedback(output, count, seed, log):
    """Require a full producer suite and exact cross-device agreement before reuse."""
    audit = runpy.run_path(str(Path(__file__).with_name("audit.py")))
    audit["gaps"](log)
    audit["producers"](log)
    devices = audit["streams"](log)[0]
    words = devices[0][2]
    audit["verify_reference"](words)
    if any(other != words for _, _, other in devices[1:]):
        raise ValueError("Producer results differ across devices")
    # Every word, including the deterministic atomics, seeds an accumulator
    # before any repeats. Randomize the ordering separately from device RNG.
    bank = np.array([bits for _, bits in words], dtype=np.uint32)
    np.random.Generator(np.random.PCG64(seed)).shuffle(bank)
    steps = 64
    transitions = Transitions(48)
    histogram = np.zeros((steps, 48), dtype=np.int64)
    prefixes = np.empty((count, 16), np.uint8)
    print(f"warp={wp.__version__} seed={seed} words={len(bank)} labels={len(set(k for k, _ in words))} "
          f"programs={count} steps={steps} operators=48", flush=True)
    with binary_output(output) as f, wp.ScopedDevice("cpu"):
        f.write(struct.pack("<8sIIII", b"WP1201D1", seed, count, steps, len(bank)))
        f.write(bank.astype("<u4", copy=False).tobytes())
        source = wp.array(bank, dtype=wp.uint32)
        for start in range(0, count, 8192):
            size = min(count - start, 8192)
            ops = wp.empty((size, steps), dtype=wp.uint8)
            trace = wp.empty((size, steps), dtype=wp.float32)
            signed_seed = seed if seed < 2**31 else seed - 2**32
            wp.launch(feedback, dim=size, inputs=[source, start, signed_seed, steps, ops, trace])
            codes = ops.numpy()
            transitions.observe(codes)
            prefixes[start:start + size] = codes[:, :16]
            for j in range(steps):
                histogram[j] += np.bincount(codes[:, j], minlength=48)
            result = trace.numpy()
            if not np.isfinite(result).all():
                raise ValueError(f"Nonfinite Warp feedback at batch {start}")
            f.write(result.astype("<f4", copy=False).tobytes())
    if len(np.unique(prefixes.view("V16"))) != count:
        raise ValueError("Duplicate 16-step program prefix")
    if count == 1_000_000 and not histogram.all():
        raise ValueError("Missing feedback operator at one or more positions")
    transitions.report("feedback", count, steps, count == 1_000_000)
    print(f"Distinct prefixes {count}, per-position frequencies {histogram.min()}..{histogram.max()}")
    print("Opcode counts", *histogram.sum(axis=0))


def main():
    """Draw a fresh seed unless the caller is replaying a particular run."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stress", type=int, default=1_000_000)
    parser.add_argument("--seed", type=int, default=secrets.randbits(32))
    parser.add_argument("--feedback", type=Path, help="Use all outputs from a completed smoke log")
    parser.add_argument("--operators", choices=(16, 32), type=int, default=32)
    output = parser.add_mutually_exclusive_group(required=True)
    output.add_argument("--output", type=Path)
    output.add_argument("--output-fd", type=int, dest="output", help=argparse.SUPPRESS)
    args = parser.parse_args()
    if not 0 <= args.seed < 2**32 or not 1 <= args.stress <= 1_000_000:
        parser.error("Use a uint32 seed and 1 to 1000000 programs")
    if wp.__version__ != "1.20.1":
        raise RuntimeError("Use warp-lang 1.20.1 for the reference")
    check_interpolation()
    if args.feedback:
        generate_feedback(args.output, args.stress, args.seed, args.feedback)
    else:
        generate(args.output, args.stress, args.seed, args.operators)


if __name__ == "__main__":
    main()
