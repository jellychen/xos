"""Regenerate shaped f32 forward values and independent VJPs using Warp 1.20.1 CPU."""

import argparse
import runpy
import struct
from pathlib import Path

import numpy as np
import warp as wp


binary_output = runpy.run_path(str(Path(__file__).with_name("reference-output.py")))["binary_output"]

BASE_LANES = 9
FORMATS = {"grid": b"WP1201L1", "uniform": b"WP1201F1", "adversarial": b"WP1201A1"}


def vector_kernel(width):
    """Keep the Warp type concrete for each tested vector width."""
    vector = wp.types.vector(length=width, dtype=wp.float32)

    @wp.kernel
    def evaluate(x: wp.array(dtype=vector), y: wp.array(dtype=vector), out: wp.array2d[float]):
        t = wp.tid()
        a = x[t]
        b = y[t]
        out[t, 0] = wp.dot(a, b)
        out[t, 1] = wp.length_sq(a)
        out[t, 2] = wp.length(a)
        out[t, 3] = wp.min(a)
        out[t, 4] = wp.max(a)
        out[t, 5] = float(wp.argmin(a))
        out[t, 6] = float(wp.argmax(a))
        out[t, 7] = wp.norm_l1(a)
        out[t, 8] = wp.norm_l2(a)
        out[t, 9] = wp.norm_huber(a)
        out[t, 10] = wp.norm_pseudo_huber(a, 2.0)
        out[t, 11] = float(len(a))
        out[t, 12] = a[t % width]
        unit = wp.normalize(a)
        smooth = wp.smooth_normalize(a, 2.0)
        absolute = wp.abs(a)
        low = wp.min(a, b)
        high = wp.max(a, b)
        product = wp.cw_mul(a, b)
        quotient = wp.cw_div(a, b)
        mix = wp.lerp(a, b, 0.25)
        sign = wp.sign(a)
        summed = a + b
        diff = a - b
        for j in range(wp.static(width)):
            out[t, 13 + j] = unit[j]
            out[t, 13 + width + j] = smooth[j]
            out[t, 13 + 2 * width + j] = absolute[j]
            out[t, 13 + 3 * width + j] = low[j]
            out[t, 13 + 4 * width + j] = high[j]
            out[t, 13 + 5 * width + j] = product[j]
            out[t, 13 + 6 * width + j] = quotient[j]
            out[t, 13 + 7 * width + j] = mix[j]
            out[t, 13 + 8 * width + j] = sign[j]
            out[t, 13 + 9 * width + j] = summed[j]
            out[t, 13 + 10 * width + j] = diff[j]
        if wp.static(width == 3):
            cross = wp.cross(a, b)
            skew = wp.skew(a)
            selected = wp.where(t % 2 == 0, a, b)
            out[t, 61] = wp.where(wp.uint32(t), a[0], b[0])
            for i in range(3):
                out[t, 46 + i] = cross[i]
                out[t, 58 + i] = selected[i]
                for j in range(3):
                    out[t, 49 + 3 * i + j] = skew[i, j]

    return evaluate, vector


def matrix_kernel(rows, cols):
    """Compare contractions, row-major addressing and small square factorizations."""
    matrix = wp.types.matrix(shape=(rows, cols), dtype=wp.float32)
    size = rows * cols
    base = 3 + 2 * size + rows * rows + rows + cols

    @wp.kernel
    def evaluate(x: wp.array(dtype=matrix), out: wp.array2d[float]):
        t = wp.tid()
        m = x[t]
        mt = wp.transpose(m)
        gram = m * mt
        right = m * m[0]
        left = mt[0] * m
        product = wp.outer(mt[0], m[0])
        out[t, 0] = wp.ddot(m, m)
        out[t, 1] = float(len(m))
        out[t, 2] = m[t % rows, (t + 1) % cols]
        for i in range(wp.static(rows)):
            for j in range(wp.static(cols)):
                out[t, 3 + j * rows + i] = mt[j, i]
                out[t, 3 + size + i * cols + j] = product[i, j]
            for k in range(wp.static(rows)):
                out[t, 3 + 2 * size + i * rows + k] = gram[i, k]
            out[t, base - rows - cols + i] = right[i]
        for j in range(wp.static(cols)):
            out[t, base - cols + j] = left[j]
        if wp.static(rows == cols):
            out[t, base] = wp.trace(m)
            out[t, base + 1] = wp.determinant(m)
            diagonal = wp.get_diag(m)
            restored = wp.diag(diagonal)
            inv = wp.inverse(m)
            for i in range(wp.static(rows)):
                out[t, base + 2 + i] = diagonal[i]
                for j in range(wp.static(cols)):
                    out[t, base + 2 + rows + i * cols + j] = restored[i, j]
                    out[t, base + 2 + rows + size + i * cols + j] = inv[i, j]

    return evaluate, matrix


def run(kernel, dtype, data, count, seeds):
    """Use a fresh cotangent for each VJP without carrying gradients between passes."""
    lanes = len(data[0])
    inputs = [wp.array(values, dtype=dtype, requires_grad=True) for values in data]
    result = wp.zeros((lanes, count), dtype=wp.float32, requires_grad=True)
    with wp.Tape() as tape:
        wp.launch(kernel, dim=lanes, inputs=inputs, outputs=[result])
    gradients = []
    for seed, targets in seeds:
        tape.zero()
        tape.backward(grads={result: wp.array(seed, dtype=wp.float32)})
        for target in targets:
            gradients.append(inputs[target].grad.numpy().copy().reshape(lanes, -1))
    values = [v.reshape(lanes, -1) for v in data] + [result.numpy()] + gradients
    if not all(np.isfinite(x).all() for x in values):
        raise ValueError("Nonfinite linear reference")
    return np.concatenate(values, axis=1)


def vectors(n, lanes, rng, distribution):
    """Include zero, mixed signs, tied extrema, binary ties and unit length."""
    kernel, dtype = vector_kernel(n)
    count = 13 + 11 * n + (16 if n == 3 else 0)
    i, j = np.indices((lanes, n))
    a = ((3 * i + 5 * j) % 11 - 5).astype(np.float32) * 0.5
    b = ((1 + (2 * i + j) % 4) * (1 - 2 * (j % 2))).astype(np.float32)
    if lanes > BASE_LANES:
        # Exact binary fractions isolate instruction order. Vary exponent,
        # signs and ties while keeping every component divisor nonzero.
        tail = (lanes - BASE_LANES, n)
        degree = rng.integers(-5, 6, (tail[0], 1))
        if distribution != "grid":
            a[BASE_LANES:] = np.ldexp(rng.uniform(-2, 2, tail).astype(np.float32), degree)
            b[BASE_LANES:] = (rng.uniform(0.125, 3, tail).astype(np.float32)
                              * rng.choice([-1, 1], size=tail))
            if distribution == "adversarial":
                # Perturb ties by one ULP, cancel adjacent products, and
                # force the unit-norm branch in both directions.
                x, y = a[BASE_LANES:], b[BASE_LANES:]
                x[::7] = np.copysign(np.float32(0), x[::7])
                x[1::7] = y[1::7]
                x[2::7, 1] = np.nextafter(x[2::7, 0], np.float32(np.inf))
                x[3::7, 1] = -x[3::7, 0]
                y[3::7, 1] = y[3::7, 0]
                x[4::7, 1:] = 0
                x[4::7, 0] = np.nextafter(np.float32(1), x[4::7, 0])
                x[5::7] = np.ldexp(x[5::7], 14)
                x[6::7] = np.ldexp(x[6::7], -14)
        else:
            a[BASE_LANES:] = np.ldexp(rng.integers(-16, 17, tail).astype(np.float32), degree - 3)
            b[BASE_LANES:] = rng.choice([-4, -2, -1, -0.5, 0.5, 1, 2, 4], size=tail)
    a[0] = 0
    a[1] = b[1]
    a[2] = -2
    a[3] = 0
    a[3, 0] = 1
    a[4, :2] = 2
    a[5] *= 0.125
    unit = np.zeros((lanes, count), dtype=np.float32)
    unit[:, 13:13+n] = b
    # Differentiate dot + 2*min - max + sum(abs + min(a,b) - 2*max(a,b)).
    loss = np.zeros_like(unit)
    loss[:, [0, 3, 4]] = [1, 2, -1]
    loss[:, 13+2*n:13+4*n] = 1
    loss[:, 13+4*n:13+5*n] = -2
    seeds = [(unit, [0]), (loss, [0, 1])]
    if n == 3:
        # Both branches and non-boolean truthiness must agree in the backward pass.
        where = np.zeros_like(unit)
        where[:, 58:62] = [1, -2, 3, -1]
        seeds.append((where, [0, 1]))
    return run(kernel, dtype, [a, b], count, seeds)


def matrices(r, c, lanes, rng, distribution):
    """Check square and rectangular inputs including zero and duplicate rows."""
    kernel, dtype = matrix_kernel(r, c)
    size = r * c
    base = 3 + 2 * size + r * r + r + c
    count = base + (2 + r + 2 * size if r == c else 0)
    i, j, k = np.indices((lanes, r, c))
    m = ((i + 2 * j + 3 * k) % 5 - 2).astype(np.float32) * 0.5
    m += 4 * np.eye(r, c, dtype=np.float32)
    if lanes > BASE_LANES:
        # Include both structured singular cases and dense, well-conditioned
        # matrices. Independent row/column layouts expose transpose mistakes.
        tail = (lanes - BASE_LANES, r, c)
        if distribution != "grid":
            values = rng.uniform(-0.875, 0.875, tail).astype(np.float32)
        else:
            values = rng.integers(-7, 8, tail).astype(np.float32) * 0.125
        values += 3.0 * np.eye(r, c, dtype=np.float32)
        m[BASE_LANES:] = np.ldexp(values, rng.integers(-2, 3, (tail[0], 1, 1)))
        if r > 1:
            m[BASE_LANES::17, -1] = m[BASE_LANES::17, 0]
        if distribution == "adversarial":
            # Separate repeated rows, a one-ULP perturbation, a rank
            # deficiency in columns and differently scaled row pairs.
            x = m[BASE_LANES:]
            x[::8] = np.copysign(np.float32(0), x[::8])
            x[1::8] = x[1::8, :, ::-1].copy()
            x[2::8, :, -1] = x[2::8, :, 0]
            x[3::8] = np.triu(x[3::8])
            x[4::8] = np.tril(x[4::8])
            if r > 1:
                x[5::8, -1] = x[5::8, 0]
                x[5::8, -1, -1] = np.nextafter(x[5::8, -1, -1], np.float32(np.inf))
                x[6::8, 0] = np.ldexp(x[6::8, 0], 9)
                x[6::8, -1] = np.ldexp(x[6::8, -1], -9)
                x[7::8, -1] = -x[7::8, 0]
    m[0] = 0
    m[1] = np.eye(r, c, dtype=np.float32)
    m[2, -1] = m[2, 0]
    m[3, 0] *= -1
    m[4] *= 0.5
    gram = np.zeros((lanes, count), dtype=np.float32)
    gram[:, 3+2*size:3+2*size+r*r] = (np.arange(r * r) % 5) - 2
    seeds = [(gram, [0])]
    if r == c:
        det = np.zeros_like(gram)
        det[:, base + 1] = 1
        inv = np.zeros_like(gram)
        inv[:, -size:] = (np.arange(size) % 5) - 2
        seeds.extend([(det, [0]), (inv, [0])])
    return run(kernel, dtype, [m], count, seeds)


def main():
    """Write deterministic row-major f32 samples in the order used by linear.cc."""
    parser = argparse.ArgumentParser(description=__doc__)
    output = parser.add_mutually_exclusive_group()
    output.add_argument("--output", type=Path)
    output.add_argument("--output-fd", type=int, dest="output", help=argparse.SUPPRESS)
    parser.add_argument("--stress", type=int, metavar="LANES",
                        help="Write a binary stress fixture using this many lanes per shape")
    parser.add_argument("--seed", type=int, default=12001)
    parser.add_argument("--distribution", choices=FORMATS, default="grid",
                        help="Choose binary fractions, general f32 or adversarial inputs")
    args = parser.parse_args()
    if isinstance(args.output, int) and args.stress is None:
        parser.error("Binary stream requires --stress")
    if not 0 <= args.seed < 2**32:
        parser.error("--seed must fit in a uint32")
    if args.distribution != "grid" and args.stress is None:
        parser.error("Non-default distributions require --stress")
    lanes = BASE_LANES if args.stress is None else args.stress
    if args.stress is not None and not (BASE_LANES < lanes <= 65536 and args.output):
        parser.error("--stress needs 10 through 65536 lanes and an explicit --output")
    rng = np.random.default_rng(args.seed)
    if wp.__version__ != "1.20.1":
        raise RuntimeError("Use warp-lang 1.20.1 for the reference")
    with wp.ScopedDevice("cpu"):
        blocks = [vectors(n, lanes, rng, args.distribution) for n in (2, 3, 4, 5, 6)]
        blocks += [matrices(r, c, lanes, rng, args.distribution) for r, c in ((1, 3), (2, 3), (3, 2), (2, 2), (3, 3), (4, 4))]
    if args.stress is not None:
        with binary_output(args.output) as output:
            # Pin the producer, schema, seed, lane count and widths. A failed
            # generation cannot be mistaken for a complete sample stream.
            tag = FORMATS[args.distribution]
            output.write(struct.pack("<8sIII", tag, args.seed, lanes, len(blocks)))
            for block in blocks:
                output.write(struct.pack("<I", block.shape[1]))
                output.write(block.astype("<f4", copy=False).tobytes())
        return
    path = args.output or Path(__file__).with_suffix(".txt")
    with path.open("w", encoding="utf-8") as output:
        for block in blocks:
            np.savetxt(output, block, fmt="%.9g")


if __name__ == "__main__":
    main()
