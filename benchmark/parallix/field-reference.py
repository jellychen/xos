"""Generate random stream outputs and individual Warp 1.20.1 noise Tape gradients."""

import argparse
from pathlib import Path
import runpy
import sys

import numpy as np
import warp as wp
from warp._src.codegen import Adjoint
from warp._src.context import builtin_functions

HERE = Path(__file__).resolve().parent
LAYOUT = runpy.run_path(str(HERE / "field-layout.py"))
OPS = set(name for name, _, _ in LAYOUT["STREAM"] + LAYOUT["ANGULAR"]) | {"noise", "pnoise", "curlnoise"}


@wp.kernel(module="unique", enable_backward=False)
def stream(seeds: wp.array[wp.int32], offsets: wp.array[wp.int32], cdf: wp.array[float],
           words: wp.array2d[wp.uint32], values: wp.array2d[float]):
    i = wp.tid()
    words[i, 0] = wp.rand_init(seeds[i])
    state = wp.rand_init(seeds[i], offsets[i])
    words[i, 1] = state
    words[i, 2] = wp.randu(state, wp.uint32(119), wp.uint32(-15))
    words[i, 3] = state
    values[i, 0] = wp.randf(state)
    words[i, 4] = state
    values[i, 1] = wp.randf(state, -2.7, 17.4)
    words[i, 5] = state
    words[i, 6] = wp.uint32(wp.sample_cdf(state, cdf))
    words[i, 7] = state
    triangle = wp.sample_triangle(state)
    words[i, 8] = state
    square = wp.sample_unit_square(state)
    words[i, 9] = state
    cube = wp.sample_unit_cube(state)
    words[i, 10] = state
    for j in range(2):
        values[i, 2+j] = triangle[j]
        values[i, 4+j] = square[j]
    for j in range(3):
        values[i, 6+j] = cube[j]


@wp.kernel(module="unique", enable_backward=False)
def angular(initial: wp.array[wp.uint32], words: wp.array2d[wp.uint32], values: wp.array2d[float]):
    i = wp.tid()
    state = initial[i]
    values[i, 0] = wp.randn(state)
    words[i, 0] = state
    ring = wp.sample_unit_ring(state)
    words[i, 1] = state
    disk = wp.sample_unit_disk(state)
    words[i, 2] = state
    first = wp.sample_unit_sphere_surface(state)
    words[i, 3] = state
    second = wp.sample_unit_sphere(state)
    words[i, 4] = state
    third = wp.sample_unit_hemisphere_surface(state)
    words[i, 5] = state
    fourth = wp.sample_unit_hemisphere(state)
    words[i, 6] = state
    for j in range(2):
        values[i, 1+j] = ring[j]
        values[i, 3+j] = disk[j]
    for j in range(3):
        values[i, 5+j] = first[j]
        values[i, 8+j] = second[j]
        values[i, 11+j] = third[j]
        values[i, 14+j] = fourth[j]


def field(name, n):
    """One compiled function per overload, keeping each VJP independent."""
    position = (wp.float32, wp.vec2, wp.vec3, wp.vec4)[n-1]
    result = (wp.vec2 if n == 2 else wp.vec3) if name == "curlnoise" else wp.float32
    curl = name == "curlnoise"
    periodic = name == "pnoise"

    @wp.kernel(module="unique")
    def run(states: wp.array[wp.uint32], points: wp.array[position], periods: wp.array2d[wp.int32],
            octaves: wp.array[wp.uint32], scale: wp.array[float], gain: wp.array[float],
            out: wp.array[result]):
        i = wp.tid()
        seed = states[i]
        p = points[i]
        if wp.static(curl):
            out[i] = wp.curlnoise(seed, p, octaves[i], scale[i], gain[i])
        elif wp.static(periodic):
            if wp.static(n == 1):
                out[i] = wp.pnoise(seed, p, periods[i, 0])
            elif wp.static(n == 2):
                out[i] = wp.pnoise(seed, p, periods[i, 0], periods[i, 1])
            elif wp.static(n == 3):
                out[i] = wp.pnoise(seed, p, periods[i, 0], periods[i, 1], periods[i, 2])
            else:
                out[i] = wp.pnoise(seed, p, periods[i, 0], periods[i, 1], periods[i, 2], periods[i, 3])
        else:
            out[i] = wp.noise(seed, p)

    return run, position, result


def resolve(program, expected):
    """Require the native compiler to bind each call to the pinned registered object."""
    hits = []

    def capture(frame, event, fn):
        if event == "return" and frame.f_code is Adjoint.resolve_func.__code__ and fn and fn.key in OPS:
            functions = builtin_functions[fn.key].overloads
            index = next(i for i, item in enumerate(functions) if fn is item)
            hits.append((fn.key, index))

    previous = sys.getprofile()
    try:
        sys.setprofile(capture)
        wp.load_module(module=program.module, device="cpu")
    finally:
        sys.setprofile(previous)
    if hits not in (expected, expected * 2):
        raise ValueError(f"Warp selected {hits}, expected {expected}")
    print("Resolved", *[f"{name}:{num}" for name, num in expected], flush=True)


def inputs(count, seed):
    """Include negative and positive cells, exact boundaries, wraparound and signed offsets."""
    rng = np.random.default_rng(seed)
    raw = rng.integers(0, 2**32, (count, 16), dtype="<u4")
    raw[:4, :2] = [[0, 0], [0xffffffff, 1], [0x80000000, 0x7fffffff], [0x7fffffff, 0xffffffff]]
    floats = raw.view("<f4")
    floats[:, 2:6] = rng.uniform(-21, 21, (count, 4))
    floats[:6, 2:6] = [[0., -0., 0., -0.], [-1., 1., -2., 2.], [-1.25, -3.5, 2.5, -0.75],
                        [0.125, 0.25, 0.5, 0.875], [-1.0000001, 0.99999994, 3.9999998, -4.0000005],
                        [-0., 3.125, -0.25, 1.875]]
    raw[:, 6:10] = rng.integers(1, 16, (count, 4))
    raw[:3, 6:10] = [[1]*4, [2, 4, 3, 7], [3, 2, 4, 1]]
    raw[:, 10] = rng.integers(0, 6, count)
    raw[:6, 10] = [1, 2, 3, 4, 5, 0]
    floats[:, 11] = rng.uniform(0.25, 2.75, count)
    floats[:, 12] = rng.uniform(-1., 1., count)
    floats[:6, 11:13] = [[2., .5], [0., 1.], [-1.5, .25], [1.5, 0.], [1.75, -.5], [2., 1.]]
    floats[:, 13:] = (2 * rng.integers(-32, 32, (count, 3)) + 1) / 32
    return raw


def streams(name, raw):
    """Preserve PCG state after every draw, not only the floating output."""
    count = len(raw)
    signed = raw.view("<i4")
    if name == "stream":
        resolve(stream, [(op, i) for op, i, _ in LAYOUT["STREAM"]])
        args = [wp.array(signed[:, 0].copy()), wp.array(signed[:, 1].copy()),
                wp.array(np.array(LAYOUT["CDF"], dtype="f"))]
        words, values = wp.empty((count, 11), dtype=wp.uint32), wp.empty((count, 9), dtype=float)
        wp.launch(stream, dim=count, inputs=args, outputs=[words, values])
        w, v = words.numpy().copy(), values.numpy().view("u4").copy()
        return np.column_stack((w[:, :4], v[:, 0], w[:, 4], v[:, 1], w[:, 5:8], v[:, 2:4], w[:, 8],
                                v[:, 4:6], w[:, 9], v[:, 6:], w[:, 10]))
    resolve(angular, [(op, i) for op, i, _ in LAYOUT["ANGULAR"]])
    words, values = wp.empty((count, 7), dtype=wp.uint32), wp.empty((count, 17), dtype=float)
    wp.launch(angular, dim=count, inputs=[wp.array(raw[:, 0].copy())], outputs=[words, values])
    w, v = words.numpy().copy(), values.numpy().view("u4").copy()
    return np.column_stack((v[:, 0], w[:, 0], v[:, 1:3], w[:, 1], v[:, 3:5], w[:, 2],
                            v[:, 5:8], w[:, 3], v[:, 8:11], w[:, 4], v[:, 11:14], w[:, 5], v[:, 14:], w[:, 6]))


def differentiate(name, n, raw):
    """Observe coordinate, state, period and octave-control gradients with non-unit cotangents."""
    count = len(raw)
    values = raw.view("<f4")
    kernel, pos, result = field(name, n)
    resolve(kernel, [(name, n - (2 if name == "curlnoise" else 1))])
    cols = (min(n, 3) if name == "curlnoise" else 1)
    x = values[:, 2:2+n].copy().squeeze()
    weight = values[:, 13:13+cols].copy().squeeze()
    args = [wp.array(raw[:, 0].copy(), requires_grad=True), wp.array(x, dtype=pos, requires_grad=True),
            wp.array(raw[:, 6:6+n].copy().view("i4"), requires_grad=True),
            wp.array(raw[:, 10].copy(), requires_grad=True),
            wp.array(values[:, 11].copy(), requires_grad=True), wp.array(values[:, 12].copy(), requires_grad=True)]
    out = wp.empty(count, dtype=result, requires_grad=True)
    with wp.Tape() as tape:
        wp.launch(kernel, dim=count, inputs=args, outputs=[out])
    tape.backward(grads={out: wp.array(weight, dtype=result)})
    points = args[1].grad.numpy().copy().reshape(count, n)
    if not np.all(np.any(points != 0, axis=0)) or not np.isfinite(points).all():
        raise ValueError("Missing or invalid coordinate gradient")
    controls = [args[0]]
    if name == "curlnoise":
        controls.extend(args[3:])
    elif name == "pnoise":
        controls.append(args[2])
    frozen = [arg.grad.numpy().copy().view("u4") for arg in controls]
    if any(a.any() for a in frozen):
        raise ValueError("Warp now differentiates a noise control")
    return np.column_stack([out.numpy().view("u4"), points.view("u4"), *frozen])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    parser.add_argument("--lanes", type=int, default=LAYOUT["LANES"])
    parser.add_argument("--seed", type=int, default=LAYOUT["SEED"])
    args = parser.parse_args()
    if wp.__version__ != "1.20.1" or sys.byteorder != "little":
        parser.error("Requires little-endian Warp 1.20.1")
    if not 6 <= args.lanes <= 1_000_000 or not 0 <= args.seed < 2**32:
        parser.error("Expected 6 to 1000000 lanes and an unsigned 32-bit seed")
    wp.config.cache_kernels = False
    raw = inputs(args.lanes, args.seed)
    with wp.ScopedDevice("cpu"), args.output.open("xb") as dest:
        np.asarray([0x50465831, args.lanes, args.seed], dtype="<u4").tofile(dest)
        raw.tofile(dest)
        for label, name, n, width in LAYOUT["programs"]():
            rows = streams(name, raw) if n == 0 else differentiate(name, n, raw)
            if rows.shape != (args.lanes, width) or rows.dtype != np.uint32:
                raise ValueError(f"Unexpected layout for {label}")
            rows.tofile(dest)


if __name__ == "__main__":
    main()
