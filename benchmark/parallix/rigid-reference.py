"""Compare quaternion and rigid-transform expressions and individual VJPs with Warp CPU."""

import argparse
import runpy
from pathlib import Path
import struct

import numpy as np
import warp as wp


binary_output = runpy.run_path(str(Path(__file__).with_name("reference-output.py")))["binary_output"]


@wp.kernel
def algebra(left: wp.array[wp.quat], right: wp.array[wp.quat], factors: wp.array[float],
            result: wp.array2d[float]):
    """Export quaternion components in xyzw order and preserve distinct scalar overloads."""
    i = wp.tid()
    a = left[i]
    b = right[i]
    t = factors[i]
    plus = a + b
    minus = a - b
    neg = -a
    pos = +a
    product = a * b
    scale = a * t
    scaled = t * a
    quotient = a / t
    reciprocal = t / b
    blend = wp.lerp(a, b, t)
    unit = wp.normalize(a)
    conjugate = wp.quat_inverse(a)
    for j in range(4):
        result[i, j] = plus[j]
        result[i, 4 + j] = minus[j]
        result[i, 8 + j] = neg[j]
        result[i, 12 + j] = pos[j]
        result[i, 16 + j] = product[j]
        result[i, 20 + j] = scale[j]
        result[i, 24 + j] = scaled[j]
        result[i, 28 + j] = quotient[j]
        result[i, 32 + j] = reciprocal[j]
        result[i, 36 + j] = blend[j]
        result[i, 40 + j] = unit[j]
        result[i, 44 + j] = conjugate[j]
    result[i, 48] = wp.dot(a, b)
    result[i, 49] = wp.length(a)
    result[i, 50] = wp.length_sq(a)


@wp.kernel
def rotate(rotations: wp.array[wp.quat], points: wp.array[wp.vec3], result: wp.array2d[float]):
    """Compare both rotation directions and basis-column construction."""
    i = wp.tid()
    q = rotations[i]
    p = points[i]
    fwd = wp.quat_rotate(q, p)
    rev = wp.quat_rotate_inv(q, p)
    basis = wp.quat_to_matrix(q)
    for j in range(3):
        result[i, j] = fwd[j]
        result[i, 3 + j] = rev[j]
        for k in range(3):
            result[i, 6 + j * 3 + k] = basis[j, k]


@wp.kernel
def poses(left: wp.array[wp.transform], right: wp.array[wp.transform], points: wp.array[wp.vec3],
          factors: wp.array[float], result: wp.array2d[float]):
    """Distinguish application to a point, a direction and a composed pose."""
    i = wp.tid()
    a = left[i]
    b = right[i]
    p = points[i]
    t = factors[i]
    named = wp.transform_multiply(a, b)
    product = a * b
    inverse = wp.transform_inverse(a)
    plus = a + b
    minus = a - b
    scale = a * t
    scaled = t * a
    blend = wp.lerp(a, b, t)
    point = wp.transform_point(a, p)
    vector = wp.transform_vector(a, p)
    position = wp.transform_get_translation(a)
    rotation = wp.transform_get_rotation(a)
    identity = wp.transform_identity()
    for j in range(7):
        result[i, j] = named[j]
        result[i, 7 + j] = product[j]
        result[i, 14 + j] = inverse[j]
        result[i, 21 + j] = plus[j]
        result[i, 28 + j] = minus[j]
        result[i, 35 + j] = scale[j]
        result[i, 42 + j] = scaled[j]
        result[i, 49 + j] = blend[j]
        result[i, 69 + j] = identity[j]
    for j in range(3):
        result[i, 56 + j] = point[j]
        result[i, 59 + j] = vector[j]
        result[i, 62 + j] = position[j]
    for j in range(4):
        result[i, 65 + j] = rotation[j]


def evaluate(kernel, data, ops):
    """Independently seed every output and record derivatives only for its arguments."""
    n = len(data[0][0])
    args = [wp.array(x, dtype=dtype, requires_grad=True) for x, dtype in data]
    width = sum(size for size, _ in ops)
    result = wp.zeros((n, width), dtype=wp.float32, requires_grad=True)
    with wp.Tape() as tape:
        wp.launch(kernel, dim=n, inputs=args, outputs=[result])
    values = [x.reshape(n, -1) for x, _ in data] + [result.numpy().copy()]
    start = 0
    for count, targets in ops:
        if targets:
            tape.zero()
            weights = np.zeros((n, width), dtype=np.float32)
            weights[:, start:start + count] = [0.75, -1.25, 2.5, -3.5, 1, 0.375, -0.5, 3, -2][:count]
            tape.backward(grads={result: wp.array(weights, dtype=wp.float32)})
            values.extend(args[j].grad.numpy().reshape(n, -1).copy() for j in targets)
        start += count
    rows = np.concatenate(values, axis=1)
    if not np.isfinite(rows).all():
        raise ValueError(f"Unexpected nonfinite reference in {kernel.key}")
    return rows


def generate(n, seed):
    """Keep nonunit quaternions, signed zeros, aliases in value and wide exponent ratios."""
    rng = np.random.default_rng(seed)
    q = rng.uniform(-1, 1, (n, 4)).astype(np.float32)
    q[::3] /= np.linalg.norm(q[::3], axis=1, keepdims=True)
    q[1::3] = np.ldexp(q[1::3], rng.integers(-9, 10, (len(q[1::3]), 1)))
    r = rng.uniform(0.0625, 2, (n, 4)).astype(np.float32) * rng.choice([-1, 1], (n, 4)).astype(np.float32)
    p, x, y = rng.uniform(-8, 8, (3, n, 3)).astype(np.float32)
    s = rng.uniform(0.03125, 2.0, n).astype(np.float32)
    s[::3] *= -1
    q[:9] = [[0, 0, 0, 1], [0, 0, 0, 0], [-0.0, 0, -0.0, -0.0], [1, 0, 0, 0],
             [0, 0, 0.6, 0.8], [0, 0, 0, -1], [1, -2, 3, -4], r[7], -r[8]]
    p[:3] = [[1, -2, 3], [1, 2, 3], [-0.0, 0.0, -0.0]]
    x[0] = 0
    y[0] = 0
    s[:4] = [1, -1, 0.5, 0.125]
    ab, a, at, bt, both = (0, 1), (0,), (0, 2), (1, 2), (0, 1, 2)
    first = [(4, t) for t in (ab, ab, a, a, ab, at, at, at, bt, both, a, a)]
    first += [(1, ab), (1, a), (1, a)]
    yield evaluate(algebra, [(q, wp.quat), (r, wp.quat), (s, float)], first)
    yield evaluate(rotate, [(q, wp.quat), (p, wp.vec3)], [(3, ab), (3, ab), (9, a)])
    poses_in = [(np.column_stack([x, q]), wp.transform), (np.column_stack([y, r]), wp.transform),
                (p, wp.vec3), (s, float)]
    last = [(7, t) for t in (ab, ab, a, ab, ab, (0, 3), (0, 3), (0, 1, 3))]
    last += [(3, at), (3, at), (3, a), (4, a), (7, ())]
    yield evaluate(poses, poses_in, last)


def main():
    """Record a compact raw-word fixture or one large streaming test."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stress", type=int)
    parser.add_argument("--seed", type=int, default=41717)
    output = parser.add_mutually_exclusive_group()
    output.add_argument("--output", type=Path)
    output.add_argument("--output-fd", type=int, dest="output", help=argparse.SUPPRESS)
    args = parser.parse_args()
    if isinstance(args.output, int) and args.stress is None:
        parser.error("Binary stream requires --stress")
    if not 0 <= args.seed < 2**32:
        parser.error("Seed must fit in uint32")
    if args.stress is not None and not (9 <= args.stress <= 65536 and args.output):
        parser.error("Use 9 to 65536 lanes with an explicit stress output")
    if wp.__version__ != "1.20.1":
        raise RuntimeError("Use warp-lang 1.20.1 for the reference")
    with wp.ScopedDevice("cpu"):
        if args.stress is None:
            with (args.output or Path(__file__).with_suffix(".txt")).open("w", encoding="ascii") as f:
                for block in generate(37, args.seed):
                    np.savetxt(f, block.view(np.uint32), fmt="%u")
            return
        with binary_output(args.output) as f:
            f.write(struct.pack("<8sIII", b"WP1201R1", args.seed, args.stress, 3))
            for block in generate(args.stress, args.seed):
                f.write(struct.pack("<I", block.shape[1]))
                f.write(block.astype("<f4", copy=False).tobytes())


if __name__ == "__main__":
    main()
