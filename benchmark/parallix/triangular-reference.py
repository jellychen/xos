"""Trace Warp CPU Cholesky and triangular solves with independent output cotangents."""

import argparse
import csv
from pathlib import Path
import sys

import numpy as np
import warp as wp
from warp._src import types
from warp._src.codegen import Adjoint
from warp._src.context import builtin_functions

# Each input is one matrix, a vector or matrix RHS, and an independent seed.
CASES = (
    ("chol", "tile_cholesky", 8, 8, False),
    ("chol-upper", "tile_cholesky", 5, 5, True),
    ("chol-inplace", "tile_cholesky_inplace", 8, 8, True),
    ("chol-keep", "tile_cholesky_inplace", 3, 3, False),
    ("solve", "tile_cholesky_solve", 8, 8, False),
    ("solve-vector", "tile_cholesky_solve", 5, 1, True),
    ("solve-inplace", "tile_cholesky_solve_inplace", 5, 3, False),
    ("solve-inplace-upper", "tile_cholesky_solve_inplace", 8, 8, True),
    ("lower", "tile_lower_solve", 8, 8, False),
    ("lower-vector", "tile_lower_solve", 3, 1, False),
    ("lower-many", "tile_lower_solve", 5, 3, False),
    ("lower-inplace", "tile_lower_solve_inplace", 8, 8, False),
    ("upper", "tile_upper_solve", 8, 8, True),
    ("upper-vector", "tile_upper_solve", 5, 1, True),
    ("upper-inplace", "tile_upper_solve_inplace", 5, 3, True),
    ("scalar", "tile_lower_solve", 1, 1, False),
    ("pair", "tile_cholesky", 2, 2, False),
    ("wide", "tile_lower_solve", 4, 16, False),
    ("chain", "tile_lower_solve", 6, 4, False),
    ("seven", "tile_cholesky_solve", 7, 9, False),
)
BACKWARD = {"tile_cholesky", "tile_lower_solve"}


def program(name, op, n, m, upper):
    """Select only the target call so each registration can be traced independently."""
    is_cholesky = op == "tile_cholesky"
    is_cholesky_inplace = op == "tile_cholesky_inplace"
    is_cholesky_solve = op == "tile_cholesky_solve"
    is_cholesky_solve_inplace = op == "tile_cholesky_solve_inplace"
    is_lower_solve = op == "tile_lower_solve"
    is_lower_solve_inplace = op == "tile_lower_solve_inplace"
    is_upper_solve = op == "tile_upper_solve"
    clear = name != "chol-keep"
    chain = name == "chain"
    shape = (n,) if m == 1 else (n, m)
    rank = 1 + len(shape)

    @wp.kernel(module="unique", enable_backward=op in BACKWARD)
    def solve(a: wp.array3d[float], rhs: wp.array(dtype=float, ndim=rank),
              output: wp.array(dtype=float, ndim=rank)):
        g = wp.tid()
        matrix = wp.tile_load(a[g], shape=(n, n), storage="shared")
        if wp.static(is_cholesky):
            if wp.static(upper):
                factor = wp.tile_cholesky(matrix, fill_mode="upper")
            else:
                factor = wp.tile_cholesky(matrix, fill_mode="lower")
            wp.tile_store(output[g], factor)
        elif wp.static(is_cholesky_inplace):
            if wp.static(upper):
                wp.tile_cholesky_inplace(matrix, fill_mode="upper", zero_opposite=wp.static(clear))
            else:
                wp.tile_cholesky_inplace(matrix, fill_mode="lower", zero_opposite=wp.static(clear))
            wp.tile_store(output[g], matrix)
        else:
            if wp.static(m == 1):
                y = wp.tile_load(rhs[g], shape=(n,), storage="shared")
            else:
                y = wp.tile_load(rhs[g], shape=(n, m), storage="shared")
            if wp.static(is_cholesky_solve):
                if wp.static(upper):
                    result = wp.tile_cholesky_solve(matrix, y, fill_mode="upper")
                else:
                    result = wp.tile_cholesky_solve(matrix, y, fill_mode="lower")
                wp.tile_store(output[g], result)
            elif wp.static(is_cholesky_solve_inplace):
                if wp.static(upper):
                    wp.tile_cholesky_solve_inplace(matrix, y, fill_mode="upper")
                else:
                    wp.tile_cholesky_solve_inplace(matrix, y, fill_mode="lower")
                wp.tile_store(output[g], y)
            elif wp.static(is_lower_solve):
                if wp.static(chain):
                    lower = wp.tile_lower_solve(wp.tile_cholesky(matrix), y)
                else:
                    lower = wp.tile_lower_solve(matrix, y)
                wp.tile_store(output[g], lower)
            elif wp.static(is_lower_solve_inplace):
                wp.tile_lower_solve_inplace(matrix, y)
                wp.tile_store(output[g], y)
            elif wp.static(is_upper_solve):
                upper_result = wp.tile_upper_solve(matrix, y)
                wp.tile_store(output[g], upper_result)
            else:
                wp.tile_upper_solve_inplace(matrix, y)
                wp.tile_store(output[g], y)
    return solve


def generate(args, stream, manifest):
    """Compare every stored entry, including the unused triangle and zero pivots."""
    groups = args.lanes // 64
    rng = np.random.default_rng(args.seed)
    print(args.lanes, args.seed, file=stream)
    writer = csv.writer(manifest)
    writer.writerow(["program", "symbol", "ordinal", "signature", "inputs"])
    selected = set()
    targets = {case[1] for case in CASES}

    def capture(frame, event, fn):
        if event == "return" and frame.f_code is Adjoint.resolve_func.__code__ and fn and fn.key in targets:
            selected.add((fn.key, builtin_functions[fn.key].overloads.index(fn)))

    def words(*arrays):
        packed = np.zeros((groups, 64, len(arrays)), dtype="f")
        for i, array in enumerate(arrays):
            values = array.reshape(groups, -1)
            packed[:, :values.shape[1], i] = values
        packed.view("u4").tofile(stream, sep=" ", format="%u")
        stream.write("\n")

    for case in CASES:
        name, op, n, m, upper = case
        grad = op in BACKWARD
        factor = op in ("tile_cholesky", "tile_cholesky_inplace")
        shape = (groups, n) if m == 1 else (groups, n, m)
        a = rng.uniform(-0.5, 0.5, (groups, n, n)).astype("f")
        diag = np.arange(n)
        a[:, diag, diag] += 2
        if factor or name == "chain":
            # Round each dot product once after accumulation in FP64. Avoid
            # dependence on the BLAS implementation used by the host.
            wide = a.astype("d")
            a = np.einsum("gik,gjk->gij", wide, wide).astype("f")
        else:
            a[0, 0, 0] = 0.
            a[1, -1, -1] = -0.
        opposite = np.tril_indices(n, -1) if upper else np.triu_indices(n, 1)
        a[:, opposite[0], opposite[1]] = 71.
        y = rng.uniform(-3, 3, shape).astype("f")
        seed = rng.uniform(-1, 1, shape).astype("f")
        x = wp.array(a, requires_grad=grad)
        rhs = wp.array(y, requires_grad=grad and not factor)
        result = wp.zeros(shape, dtype=float, requires_grad=grad)
        kernel = program(*case)
        selected.clear()
        previous = sys.getprofile()
        try:
            sys.setprofile(capture)
            with wp.Tape() as tape:
                wp.launch_tiled(kernel, dim=groups, inputs=[x, rhs], outputs=[result], block_dim=64)
        finally:
            sys.setprofile(previous)
        expected = {(op, 0)}
        if name == "chain":
            expected.add(("tile_cholesky", 0))
        if selected != expected:
            raise ValueError(f"Unexpected overload {name} {selected}")
        fn = builtin_functions[op].overloads[0]
        params = ", ".join(f"{k}={types.type_repr(v)}" for k, v in fn.input_types.items())
        writer.writerow([name, "warp." + op, 0, str(fn.signature), params])
        outputs = [result.numpy().copy()]
        if grad:
            tape.backward(grads={result: wp.array(seed)})
            outputs.append(x.grad.numpy().copy())
            if not factor:
                outputs.append(rhs.grad.numpy().copy())
            if np.any(outputs[1][:, opposite[0], opposite[1]]):
                raise ValueError(f"Gradient leaked into the opposite triangle for {name}")
        if any(not np.isfinite(t).all() or not np.any(t) for t in outputs):
            raise ValueError(f"Invalid output for {name}")
        print(name, file=stream)
        words(a, y, seed)
        words(*outputs)
        print("Confirmed", name, len(outputs), flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--manifest", type=Path, required=True)
    parser.add_argument("--lanes", type=int, default=256)
    parser.add_argument("--seed", type=int, default=2855771)
    args = parser.parse_args()
    if (wp.__version__ != "1.20.1" or sys.byteorder != "little" or not 0 <= args.seed < 2**32
            or not 256 <= args.lanes <= 1_000_000 or args.lanes % 64):
        parser.error("Use little-endian Warp 1.20.1, 256..1000000 lanes in groups of 64 and a uint32 seed")
    wp.config.cache_kernels = False
    with wp.ScopedDevice("cpu"), args.output.open("x", encoding="ascii") as stream, \
            args.manifest.open("x", encoding="ascii", newline="") as manifest:
        generate(args, stream, manifest)
