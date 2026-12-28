"""Trace Warp 1.20.1 tile operations and their separate CPU Tape gradients."""

import argparse
import csv
from pathlib import Path
import re
import runpy
import sys

import numpy as np
import warp as wp
from warp._src import types
from warp._src.codegen import Adjoint
from warp._src.context import builtin_functions

LAYOUT = runpy.run_path(str(Path(__file__).with_name("tile-adjoint-layout.py")))
CASES, GRAD = LAYOUT["CASES"], LAYOUT["GRAD"]
MATRIX = ("transpose", "product", "accumulate", "compose", "diagonal")


@wp.func
def square(value: float):
    return value * value


@wp.func
def triple(left: float, right: float, other: float):
    return left * right + other


@wp.func
def eight(a: float, b: float, c: float, d: float, e: float, f: float, g: float, h: float):
    return a * b + c * d + e * f + g * h


def program(case):
    """Compile each target independently so the resolver trace identifies its program."""
    matrix = case in MATRIX
    rank = 3 if matrix else 2

    @wp.kernel(module="unique", enable_backward=case in GRAD)
    def run(x: wp.array(dtype=float, ndim=rank), y: wp.array(dtype=float, ndim=rank),
            z: wp.array(dtype=float, ndim=rank), out: wp.array(dtype=float, ndim=rank),
            payload: wp.array(dtype=float, ndim=rank)):
        g = wp.tid()
        if wp.static(matrix):
            a = wp.tile_load(x[g], shape=(8, 8))
            if wp.static(case == "transpose"):
                wp.tile_store(out[g], wp.tile_transpose(a), offset=(0, 0))
            elif wp.static(case == "product"):
                b = wp.tile_load(y[g], shape=(8, 8))
                wp.tile_store(out[g], wp.tile_matmul(a, b))
            elif wp.static(case == "accumulate"):
                b = wp.tile_load(y[g], shape=(8, 8))
                c = wp.tile_load(z[g], shape=(8, 8))
                wp.tile_matmul(a, b, c)
                wp.tile_store(out[g], c)
            elif wp.static(case == "compose"):
                b = wp.tile_load(y[g], shape=(8, 8))
                # The same operand reaches the result through two paths.
                wp.tile_store(out[g], wp.tile_matmul(wp.tile_transpose(a), wp.tile_map(wp.mul, a, b)))
            else:
                d = wp.tile_load(y[g, 0], shape=8)
                wp.tile_store(out[g], wp.tile_diag_add(a, d))
        else:
            a = wp.tile_load(x[g], shape=64)
            if wp.static(case in ("shared_add", "shared_sub", "shared_mul", "shared_div")):
                b = wp.tile_load(y[g], shape=64)
                if wp.static(case == "shared_add"):
                    wp.tile_store(out[g], a + b)
                elif wp.static(case == "shared_sub"):
                    wp.tile_store(out[g], a - b)
                elif wp.static(case == "shared_mul"):
                    wp.tile_store(out[g], a * b)
                else:
                    wp.tile_store(out[g], a / b)
            elif wp.static(case == "shared_neg"):
                wp.tile_store(out[g], -a)
            elif wp.static(case in ("post_mul", "pre_mul", "post_div", "pre_div")):
                scale = y[g, 0]
                if wp.static(case == "post_mul"):
                    wp.tile_store(out[g], a * scale)
                elif wp.static(case == "pre_mul"):
                    wp.tile_store(out[g], scale * a)
                elif wp.static(case == "post_div"):
                    wp.tile_store(out[g], a / scale)
                else:
                    wp.tile_store(out[g], scale / a)
            elif wp.static(case == "transfer"):
                for i in range(64):
                    value = wp.tile(float(x[g, i]))
                    out[g, i] = wp.untile(value * 2.0)
            elif wp.static(case in ("extract2", "extract3", "extract4")):
                b = wp.tile_load(y[g], shape=64)
                idx = (17 * g + 13) % 64
                if wp.static(case == "extract2"):
                    scale = wp.tile_extract(wp.tile_reshape(a, shape=(8, 8)), idx // 8, idx % 8)
                elif wp.static(case == "extract3"):
                    scale = wp.tile_extract(wp.tile_reshape(a, shape=(4, 4, 4)), idx // 16, idx // 4 % 4, idx % 4)
                else:
                    scale = wp.tile_extract(wp.tile_reshape(a, shape=(2, 4, 4, 2)), idx // 32, idx // 8 % 4, idx // 2 % 4, idx % 2)
                wp.tile_store(out[g], b * scale)
            elif wp.static(case == "reshape"):
                plane = wp.tile_squeeze(wp.tile_reshape(a, shape=(1, 8, 1, 8)), axis=(0, -2))
                wp.tile_store(out[g], wp.tile_reshape(wp.tile_transpose(plane), shape=(64,)))
            elif wp.static(case == "assign"):
                dst = wp.tile_load(x[g], shape=64, storage="shared")
                src = wp.tile_load(y[g], shape=64, storage="shared")
                wp.tile_assign(dst, src[5:29:2], offset=(19,))
                wp.tile_store(out[g], dst)
            elif wp.static(case == "overlap"):
                dst = wp.tile_load(x[g], shape=64, storage="shared")
                wp.tile_assign(dst, dst[0:51], offset=(13,))
                wp.tile_store(out[g], dst)
            elif wp.static(case in ("axis", "columns")):
                grid = wp.tile_reshape(a, shape=(8, 8))
                if wp.static(case == "axis"):
                    wp.tile_store(out[g], wp.tile_sum(grid, axis=0))
                else:
                    wp.tile_store(out[g], wp.tile_sum(grid, axis=1))
            elif wp.static(case == "astype"):
                half = wp.tile_astype(a, dtype=wp.float16)
                wp.tile_store(out[g], wp.tile_astype(half, dtype=wp.float32))
            elif wp.static(case in ("indexed", "indexed_load", "indexed_store")):
                indices = wp.tile_astype(wp.tile_load(y[g], shape=64), dtype=wp.int32)
                if wp.static(case == "indexed"):
                    wp.tile_store(out[g], a[indices])
                elif wp.static(case == "indexed_load"):
                    wp.tile_store(out[g], wp.tile_load_indexed(x[g], indices=indices, shape=(64,), axis=0))
                else:
                    wp.tile_store_indexed(out[g], indices=indices, t=a, axis=0)
            elif wp.static(case in ("bits_and", "bits_or", "bits_xor")):
                left = wp.tile_astype(a, dtype=wp.uint32)
                right = wp.tile_astype(wp.tile_load(y[g], shape=64), dtype=wp.uint32)
                if wp.static(case == "bits_and"):
                    wp.tile_store(out[g], wp.tile_astype(left & right, dtype=wp.float32))
                elif wp.static(case == "bits_or"):
                    wp.tile_store(out[g], wp.tile_astype(left | right, dtype=wp.float32))
                else:
                    wp.tile_store(out[g], wp.tile_astype(left ^ right, dtype=wp.float32))
            elif wp.static(case == "empty_int"):
                blank = wp.tile_empty(shape=64, dtype=float, storage="shared")
                wp.tile_assign(blank, a)
                wp.tile_store(out[g], blank)
            elif wp.static(case == "thread_tuple"):
                block = wp.tile_from_thread(shape=(8, 8), value=float(x[g, 0]), thread_idx=0)
                wp.tile_store(out[g], wp.tile_reshape(block, shape=(64,)))
            elif wp.static(case == "thread_int"):
                wp.tile_store(out[g], wp.tile_from_thread(shape=64, value=float(x[g, 0]), thread_idx=0))
            elif wp.static(case == "scatter_add1"):
                dst = wp.tile_reshape(a, shape=(64,))
                for i in range(64):
                    k = (i * 5 + 3 + g) % 37
                    wp.tile_scatter_add(dst, k, y[g, i], (i + g) % 3 != 1)
                wp.tile_store(out[g], wp.tile_reshape(dst, shape=(64,)))
            elif wp.static(case == "scatter_add2"):
                dst = wp.tile_reshape(a, shape=(8, 8))
                for i in range(64):
                    k = (i * 5 + 3 + g) % 37
                    wp.tile_scatter_add(dst, k // 8, k % 8, y[g, i], (i + g) % 3 != 1)
                wp.tile_store(out[g], wp.tile_reshape(dst, shape=(64,)))
            elif wp.static(case == "scatter_add3"):
                dst = wp.tile_reshape(a, shape=(4, 4, 4))
                for i in range(64):
                    k = (i * 5 + 3 + g) % 37
                    wp.tile_scatter_add(dst, k // 16, k // 4 % 4, k % 4, y[g, i], (i + g) % 3 != 1)
                wp.tile_store(out[g], wp.tile_reshape(dst, shape=(64,)))
            elif wp.static(case == "scatter_add4"):
                dst = wp.tile_reshape(a, shape=(2, 4, 4, 2))
                for i in range(64):
                    k = (i * 5 + 3 + g) % 37
                    wp.tile_scatter_add(dst, k // 32, k // 8 % 4, k // 2 % 4, k % 2, y[g, i], (i + g) % 3 != 1)
                wp.tile_store(out[g], wp.tile_reshape(dst, shape=(64,)))
            elif wp.static(case == "scatter_masked1"):
                dst = wp.tile_reshape(a, shape=(64,))
                for i in range(64):
                    k = (i * 5 + 3 + g) % 64
                    wp.tile_scatter_masked(dst, k, y[g, i], (i + g) % 3 != 1)
                wp.tile_store(out[g], wp.tile_reshape(dst, shape=(64,)))
            elif wp.static(case == "scatter_masked2"):
                dst = wp.tile_reshape(a, shape=(8, 8))
                for i in range(64):
                    k = (i * 5 + 3 + g) % 64
                    wp.tile_scatter_masked(dst, k // 8, k % 8, y[g, i], (i + g) % 3 != 1)
                wp.tile_store(out[g], wp.tile_reshape(dst, shape=(64,)))
            elif wp.static(case == "scatter_masked3"):
                dst = wp.tile_reshape(a, shape=(4, 4, 4))
                for i in range(64):
                    k = (i * 5 + 3 + g) % 64
                    wp.tile_scatter_masked(dst, k // 16, k // 4 % 4, k % 4, y[g, i], (i + g) % 3 != 1)
                wp.tile_store(out[g], wp.tile_reshape(dst, shape=(64,)))
            elif wp.static(case == "scatter_masked4"):
                dst = wp.tile_reshape(a, shape=(2, 4, 4, 2))
                for i in range(64):
                    k = (i * 5 + 3 + g) % 64
                    wp.tile_scatter_masked(dst, k // 32, k // 8 % 4, k // 2 % 4, k % 2, y[g, i], (i + g) % 3 != 1)
                wp.tile_store(out[g], wp.tile_reshape(dst, shape=(64,)))
            elif wp.static(case == "copy"):
                wp.tile_store(out[g], a, offset=0)
            elif wp.static(case == "sum"):
                wp.tile_store(out[g], wp.tile_broadcast(wp.tile_sum(a), shape=(64,)))
            elif wp.static(case == "dot"):
                b = wp.tile_load(y[g], shape=64)
                wp.tile_store(out[g], wp.tile_broadcast(wp.tile_dot(a, b), shape=(64,)))
            elif wp.static(case == "broadcast"):
                b = wp.tile_load(x[g], shape=1, storage="shared")
                wp.tile_store(out[g], wp.tile_broadcast(b, shape=(64,)))
            elif wp.static(case == "axpy"):
                b = wp.tile_load(y[g], shape=64, storage="shared")
                alpha = wp.tile_load(z[g], shape=1, storage="shared")
                wp.tile_axpy(wp.tile_extract(alpha, 0), a, b)
                wp.tile_store(out[g], b)
            elif wp.static(case == "dynamic"):
                b = wp.tile_load(y[g], shape=64, storage="shared")
                alpha = wp.tile_load(z[g], shape=64, storage="shared")
                wp.tile_axpy(wp.tile_extract(alpha, (g * 17 + 3) % 64), a, b)
                wp.tile_store(out[g], b)
            elif wp.static(case == "eight"):
                b = wp.tile_load(y[g], shape=64)
                c = wp.tile_load(z[g], shape=64)
                wp.tile_store(out[g], wp.tile_map(eight, a, b, c, a, b, c, a, b))
            elif wp.static(case == "square"):
                wp.tile_store(out[g], wp.tile_map(square, a))
            elif wp.static(case == "mul"):
                b = wp.tile_load(y[g], shape=64)
                wp.tile_store(out[g], wp.tile_map(wp.mul, a, b))
            elif wp.static(case == "triple"):
                b = wp.tile_load(y[g], shape=64)
                c = wp.tile_load(z[g], shape=64)
                wp.tile_store(out[g], wp.tile_map(triple, a, b, c))
            elif wp.static(case == "scan"):
                wp.tile_store(out[g], wp.tile_scan_inclusive(a))
            elif wp.static(case == "exclusive"):
                wp.tile_store(out[g], wp.tile_scan_exclusive(a))
            elif wp.static(case == "scan_min"):
                wp.tile_store(out[g], wp.tile_scan_min_inclusive(a))
            elif wp.static(case == "scan_max"):
                wp.tile_store(out[g], wp.tile_scan_max_inclusive(a))
            elif wp.static(case == "minimum"):
                wp.tile_store(out[g], wp.tile_broadcast(wp.tile_min(a), shape=(64,)))
            elif wp.static(case == "maximum"):
                wp.tile_store(out[g], wp.tile_broadcast(wp.tile_max(a), shape=(64,)))
            elif wp.static(case == "argmin"):
                wp.tile_store(out[g], wp.tile_full(shape=(64,), value=float(wp.tile_argmin(a)[0])))
            elif wp.static(case == "argmax"):
                wp.tile_store(out[g], wp.tile_full(shape=(64,), value=float(wp.tile_argmax(a)[0])))
            elif wp.static(case == "sort"):
                keys = wp.tile_load(x[g], shape=64, storage="shared")
                values = wp.tile_load(y[g], shape=64, storage="shared")
                wp.tile_sort(keys, values)
                wp.tile_store(out[g], keys)
                wp.tile_store(payload[g], values)
            elif wp.static(case == "ones_tuple"):
                wp.tile_store(out[g], wp.tile_ones(shape=(64,), dtype=float))
            elif wp.static(case == "zeros_tuple"):
                wp.tile_store(out[g], wp.tile_zeros(shape=(64,), dtype=float))
            elif wp.static(case == "full_tuple"):
                wp.tile_store(out[g], wp.tile_full(shape=(64,), value=-3.5))
            elif wp.static(case == "range"):
                wp.tile_store(out[g], wp.tile_arange(64))
            elif wp.static(case == "ones"):
                wp.tile_store(out[g], wp.tile_ones(shape=64, dtype=float))
            elif wp.static(case == "zeros"):
                wp.tile_store(out[g], wp.tile_zeros(shape=64, dtype=float))
            elif wp.static(case == "full"):
                wp.tile_store(out[g], wp.tile_full(shape=64, value=-3.5))

    return run


def evaluate(case, groups, seed):
    """Use exact binary fractions and lane-varying weights to distinguish transposed adjoints."""
    rng = np.random.default_rng([seed, *case.encode("ascii")])
    shape = (groups, 8, 8) if case in MATRIX else (groups, 64)
    source = [(rng.integers(-8, 8, shape) * 2 + 1).astype("f") / 8.0 for _ in range(4)]
    if case in ("argmin", "argmax", "sort", "minimum", "maximum"):
        source[0] = np.stack([rng.permutation(64) - 32 for _ in range(groups)]).astype("f")
    if case.startswith("bits_"):
        source[:2] = [rng.integers(0, 2**23, shape).astype("f") for _ in range(2)]
    if case.startswith("indexed"):
        source[1] = np.stack([rng.permutation(64) for _ in range(groups)]).astype("f")
        if case != "indexed_store":
            source[1][:, 16:] %= 19
    if case == "astype":
        source[0] = rng.uniform(-5, 5, shape).astype("f")
        source[3] = rng.uniform(-1, 1, shape).astype("f")
    inputs = [wp.array(value, requires_grad=case in GRAD) for value in source[:3]]
    output = wp.zeros_like(inputs[0], requires_grad=case in GRAD)
    payload = wp.zeros_like(inputs[0], requires_grad=False)
    selected = set()
    kernel = program(case)

    names = {t.split(":")[0] for t in LAYOUT["TARGETS"][case]}

    def capture(frame, event, fn):
        if event == "return" and frame.f_code is Adjoint.resolve_func.__code__ and fn and fn.key in names:
            base = fn.generic_parent if fn.generic_parent is not None else fn
            selected.add((fn.key, builtin_functions[fn.key].overloads.index(base)))

    previous = sys.getprofile()
    try:
        sys.setprofile(capture)
        with wp.Tape() as tape:
            wp.launch_tiled(kernel, dim=groups, inputs=inputs, outputs=[output, payload], block_dim=64)
    finally:
        sys.setprofile(previous)
    results = [output.numpy()]
    if case == "sort":
        results.append(payload.numpy())
    if case in GRAD:
        tape.backward(grads={output: wp.array(source[3])})
        results.extend(a.grad.numpy() for a in inputs)
    rows = np.column_stack([v.flatten().view("u4") for v in (*source, *results)])
    return selected, rows


def generate(stream, table, groups, seed):
    """Only credit actual target overloads; helper calls do not create extra evidence."""
    writer = csv.writer(table)
    writer.writerow(["program", "symbol", "ordinal", "signature", "inputs", "gradient"])
    for case in CASES:
        selected, rows = evaluate(case, groups, seed)
        for target in LAYOUT["TARGETS"][case]:
            name, index = target.split(":")
            if (name, int(index)) not in selected:
                raise ValueError(f"Missing target {case} {target}: {selected}")
            overload = builtin_functions[name].overloads[int(index)]
            if bool(overload.is_differentiable) != (case in GRAD):
                raise ValueError(f"Changed derivative flag for {target}")
            signature = re.sub(r" at 0x[0-9a-fA-F]+", "", str(overload.signature))
            parameters = ", ".join(f"{k}={types.type_repr(v)}" for k, v in overload.input_types.items())
            writer.writerow([case, "warp." + name, index, signature, parameters, int(case in GRAD)])
        print(f"Confirmed {case}, {rows.shape}, " + " ".join(f"{s}:{i}" for s, i in sorted(selected)), flush=True)
        print(case, groups, seed, rows.shape[1] - 4, file=stream)
        np.savetxt(stream, rows, fmt="%u")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--manifest", type=Path, required=True)
    parser.add_argument("--seed", type=int, default=LAYOUT["SEED"])
    parser.add_argument("--groups", type=int, default=LAYOUT["GROUPS"])
    args = parser.parse_args()
    if wp.__version__ != "1.20.1" or sys.byteorder != "little":
        parser.error("Use little-endian Warp 1.20.1")
    if not 1 <= args.groups <= 4096 or not 0 <= args.seed < 2**32:
        parser.error("Use 1..4096 groups and a uint32 seed")
    wp.config.cache_kernels = False
    with wp.ScopedDevice("cpu"), args.output.open("x", encoding="ascii") as stream, \
            args.manifest.open("x", encoding="ascii", newline="") as table:
        generate(stream, table, args.groups, args.seed)


if __name__ == "__main__":
    main()

