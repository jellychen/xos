"""Run the original Warp 1.20.1 CPU searches on raw sorted arrays of all scalar widths."""

import argparse
from pathlib import Path
import runpy
import sys

import numpy as np
import warp as wp
from warp._src.codegen import Adjoint
from warp._src.context import builtin_functions

LAYOUT = runpy.run_path(str(Path(__file__).with_name("search-layout.py")))


def program(dtype, generic):
    """Keep the raw key, search result and private storage observable independently."""
    full_op, part_op = (builtin_functions["lower_bound"].overloads[i] for i in (12, 25))

    @wp.kernel(module="unique", enable_backward=False)
    def run(xs: wp.array[dtype], keys: wp.array[dtype], bounds: wp.array2d[int],
            positions: wp.array2d[int], copies: wp.array2d[dtype]):
        i = wp.tid()
        key = keys[i]
        if wp.static(generic):
            full = wp.static(full_op)(xs, key)
            part = wp.static(part_op)(xs, bounds[i, 0], bounds[i, 1], key)
        else:
            full = wp.lower_bound(xs, key)
            part = wp.lower_bound(xs, bounds[i, 0], bounds[i, 1], key)
        start = i % (len(xs) - 6)
        local = wp.empty(shape=7, dtype=dtype)
        for j in range(7):
            local[j] = xs[start + j]
        if wp.static(generic):
            slot = wp.static(full_op)(local, key)
        else:
            slot = wp.lower_bound(local, key)
        zeros = wp.zeros(shape=(2, 3), dtype=dtype)
        zeros[1, i % 3] = key
        positions[i, 0] = full
        positions[i, 1] = part
        positions[i, 2] = slot
        positions[i, 3] = len(xs)
        copies[i, 0] = xs[full]
        copies[i, 1] = local[slot]
        copies[i, 2] = zeros[i % 2, i % 3]
    return run


def inputs(name, rng, lanes):
    """Sample bit patterns without casting signed extrema or NaNs through Python floats."""
    count = LAYOUT["count"](lanes)
    bits = int(name[-2:]) if name[-2:].isdigit() else 8
    sign = 1 << (bits - 1)
    mask = sign * 2 - 1
    unit = np.dtype(f"u{bits // 8}")

    def random(size):
        return rng.integers(0, mask, size=size, dtype=unit, endpoint=True)

    if "float" in name:
        inf = {"float16": 0x7c00, "bfloat16": 0x7f80, "float32": 0x7f800000,
               "float64": 0x7ff0000000000000}[name]
        values = [sign + inf, sign + inf - 1, sign + 2, sign + 1, sign, 0, 0, 1, 2, inf - 1, inf]
        extra = [inf + 1, mask, inf + 3, sign + inf + 1]
        samples = (int(x) for x in random(2 * count))
        values.extend(v for v in samples if (v & (sign - 1)) <= inf)

        def order(x):
            return sign - (x & (sign - 1)) if x & sign else sign + x
    else:
        extra = []
        values = [0, 0, 1, 2, sign - 2, sign - 1, sign, sign + 1, mask - 1, mask]
        values.extend(map(int, random(count)))

        def order(x):
            return x ^ sign if name.startswith("int") else x

    # Repeated middle entries distinguish lower_bound from an arbitrary equal element.
    xs = np.array(sorted(values[:count - 9] + values[3:12], key=order), dtype=unit)
    keys = random(lanes)
    keys[:count] = rng.permutation(xs)
    keys[count:count + len(extra)] = extra
    keys[0:count:5] = rng.choice(xs, len(keys[0:count:5]))
    bounds = np.sort(rng.integers(0, count + 1, (lanes, 2), dtype=np.int32), axis=1)
    bounds[:5] = [[0, 0], [count, count], [3, 4], [0, count], [5, 5]]
    return xs, keys, bounds


def words(data):
    """Represent a narrow scalar in one u32 slot and a wide scalar in two low-first slots."""
    if data.itemsize == 8:
        return np.ascontiguousarray(data).view("u4").ravel()
    return data.astype("u4").ravel()


def verify_indices(name, xs, keys, bounds, positions):
    """Compare against independent insertion points without converting NaNs through host floats."""
    count = len(xs)
    sign = 1 << (xs.itemsize * 8 - 1)
    if "float" in name:
        inf = {"float16": 0x7c00, "bfloat16": 0x7f80, "float32": 0x7f800000,
               "float64": 0x7ff0000000000000}[name]

        def ordered(raw):
            # Both zeros compare equal. No element is less than a NaN key.
            magnitude = raw & (sign - 1)
            return np.where(magnitude > inf, 0,
                            np.where(raw < sign, sign + magnitude, sign - magnitude))
    else:
        def ordered(raw):
            return raw ^ sign if name.startswith("int") else raw

    ordered_xs, ordered_keys = ordered(xs), ordered(keys)
    if np.any(ordered_xs[:-1] > ordered_xs[1:]):
        raise ValueError(f"Unsorted reference table for {name}")
    insertion = np.searchsorted(ordered_xs, ordered_keys)
    full = np.minimum(insertion, count - 1)
    begin, end = bounds.T
    part = np.maximum(begin, np.minimum(insertion, end - 1))
    start = np.arange(len(keys)) % (count - 6)
    local = np.clip(insertion - start, 0, 6)
    expected = np.column_stack((full, part, local, np.full_like(full, count)))
    if not np.array_equal(expected, positions):
        row, col = np.argwhere(expected != positions)[0]
        raise ValueError(f"{name} row {row} field {col}: {expected[row, col]} != Warp {positions[row, col]}")


def evaluate(name, rng, lanes, generic):
    """Collect actual selected registrations and the observable outputs of a CPU launch."""
    xs, keys, bounds = inputs(name, rng, lanes)
    dtype = getattr(wp, name)
    kernel = program(dtype, generic)
    if generic:
        # Reversed ranges also skip the native while loop and return begin.
        bounds[5:9] = [[len(xs), 0], [1, 0], [10, 2], [len(xs) - 1, len(xs)]]
    positions = wp.empty((lanes, 4), dtype=wp.int32)
    copies = wp.empty((lanes, 3), dtype=dtype)
    args = [wp.array(xs).view(dtype), wp.array(keys).view(dtype), wp.array(bounds)]
    selected = set()

    def capture(frame, event, fn):
        if (event == "return" and frame.f_code is Adjoint.resolve_func.__code__ and fn
                and fn.key in ("lower_bound", "empty", "zeros", "len")):
            selected.add((fn.key, builtin_functions[fn.key].overloads.index(fn)))

    previous = sys.getprofile()
    try:
        sys.setprofile(capture)
        wp.launch(kernel, dim=lanes, inputs=args, outputs=[positions, copies])
    finally:
        sys.setprofile(previous)
    print(name, sorted(selected), flush=True)
    if selected != set(LAYOUT["targets"](name, generic)):
        raise ValueError(f"Unexpected overload resolution for {name}")
    verify_indices(name, xs, keys, bounds, positions.numpy())
    raw = copies.view(getattr(wp, "uint" + str(xs.itemsize * 8))).numpy()
    output = np.column_stack((positions.numpy().view("u4"), words(raw).reshape(lanes, -1)))
    return np.concatenate([words(xs), words(keys), bounds.view("u4").ravel(), output.ravel()])


def verify_rank():
    """Require Warp to reject both populated and empty matrices before running any lane."""
    @wp.kernel(module="unique", enable_backward=False)
    def check(xs: wp.array[float], out: wp.array[int]):
        i = wp.tid()
        if i > 0:
            out[i] = wp.lower_bound(xs, 1.0)
        else:
            out[i] = 42

    # Only the sentinel lane can execute, even if a future launcher stops
    # validating ranks. A successful one-dimensional launch is the control.
    for shape in ((2, 3), (0, 3), (6,)):
        output = wp.zeros(1, dtype=int)
        try:
            wp.launch(check, dim=1, inputs=[wp.zeros(shape, dtype=float)], outputs=[output])
        except RuntimeError as error:
            if (len(shape) != 2 or "argument 'xs' expects an array with 1 dimension(s)" not in str(error)
                    or "passed array has 2 dimension(s)" not in str(error) or output.numpy()[0] != 0):
                raise
        else:
            if len(shape) != 1 or output.numpy()[0] != 42:
                raise ValueError(f"Unexpected launch for shape {shape}")
    print("Verified Warp input ranks and untouched output on rejection", flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", required=True, type=Path)
    parser.add_argument("--lanes", type=int, default=LAYOUT["LANES"])
    parser.add_argument("--seed", type=int, default=LAYOUT["SEED"])
    parser.add_argument("--generic", action="store_true",
                        help="Explicitly call both generic Warp registrations and trace the actual resolution")
    args = parser.parse_args()
    if wp.__version__ != "1.20.1" or not 128 <= args.lanes <= 1048576 or not 0 <= args.seed < 2**32:
        parser.error("Expected Warp 1.20.1, 128..1048576 probes and a u32 seed")
    if sys.byteorder != "little":
        parser.error("Use a little-endian CPU for raw word extraction")
    # Resolve each overload in this process even when a compiled object already exists.
    wp.config.cache_kernels = False
    wp.init()
    rng = np.random.default_rng(args.seed)
    with args.output.open("x", encoding="ascii") as stream, wp.ScopedDevice("cpu"):
        for name in LAYOUT["TYPES"]:
            data = evaluate(name, rng, args.lanes, args.generic)
            print(name, args.lanes, args.seed, *data, file=stream)
        verify_rank()


if __name__ == "__main__":
    main()

