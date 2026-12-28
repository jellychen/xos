"""Trace pivoted LU and LDLT factors, swaps, status and reverse sweeps on Warp 1.20.1 CPU."""

import argparse
import csv
from pathlib import Path
import sys

import numpy as np
import warp as wp
from warp._src import types
from warp._src.codegen import Adjoint
from warp._src.context import builtin_functions

MODES = ("lu", "lower", "upper")
CASES = [(mode, n, True) for n in range(1, 9) for mode in MODES] + [(mode, 8, False) for mode in MODES]


def program(mode, n, backward):
    """Compile each size and triangle separately to check the actual built-in selection."""
    lu = mode == "lu"
    upper = mode == "upper"

    @wp.kernel(module="unique", enable_backward=backward)
    def run(a: wp.array3d[float], f: wp.array3d[float], p: wp.array2d[int], info: wp.array[int]):
        g = wp.tid()
        x = wp.tile_load(a[g], shape=(n, n), storage="shared")
        if wp.static(lu):
            factors, swaps, status = wp.tile_lu(x)
        elif wp.static(upper):
            factors, swaps, status = wp.tile_ldlt(x, fill_mode="upper")
        else:
            factors, swaps, status = wp.tile_ldlt(x)
        wp.tile_store(f[g], factors)
        wp.tile_store(p[g], swaps)
        info[g] = status[0]
    return run


def matrices(mode, n, backward, groups, rng):
    """Exercise pivot ties, row swaps, blocks and poisoned unstored triangles."""
    x = rng.uniform(-2, 2, (groups, n, n)).astype("f")
    x[0] = np.eye(n, dtype="f")
    x[1] = x[0, ::-1]
    if not backward:
        x[0] = 0
        x[1] = 1
        x[2] = np.diag([2, 0, 3, -1, 1, 0, 2, 1])
        x[3:] = 0
        d = np.arange(n)
        x[3:, d, d] = rng.integers(1, 9, size=(groups - 3, n))
        x[np.arange(3, groups), np.arange(3, groups) % n, np.arange(3, groups) % n] = 0
    elif n >= 2:
        x[2] = np.eye(n)
        x[2, 0, 0] = 0
        x[2, 0, -1] = x[2, -1, 0] = 1
        x[2, -1, -1] = 0
        x[3] = np.eye(n)
        x[3, 1, 0] = x[3, 0, 1] = -1
        x[3, 1, 1] = -3
        if n >= 4 and mode != "lu":
            # A nonzero trailing column exercises both block multipliers.
            block = np.eye(n, dtype="f")
            block[:3, :3] = [[0, 1, 0.25], [1, 0, -0.5], [0.25, -0.5, 1]]
            x[4] = np.ldexp(block, -80)
            x[5] = np.ldexp(block, 80)
            x[6] = np.eye(n)
            x[6, :4, :4] = [[0, 0, 0, 2], [0, 0, 3, 0], [0, 3, 0, 0], [2, 0, 0, 0]]
    if mode != "lu":
        i, j = np.tril_indices(n, -1) if mode == "upper" else np.triu_indices(n, 1)
        x[:, i, j] = 71.
    return x


def generate(args, stream, manifest):
    """Check every selected signature and store only actual Warp words plus explicit padding."""
    groups = args.lanes // 64
    rng = np.random.default_rng(args.seed)
    print(args.lanes, args.seed, file=stream)
    writer = csv.writer(manifest)
    writer.writerow(["program", "symbol", "ordinal", "signature", "inputs"])
    selected = set()

    def capture(frame, event, fn):
        if (event == "return" and frame.f_code is Adjoint.resolve_func.__code__ and fn
                and fn.key in ("tile_lu", "tile_ldlt")):
            selected.add((fn.key, builtin_functions[fn.key].overloads.index(fn)))

    def words(*arrays):
        packed = np.zeros((groups, 64, len(arrays)), dtype="u4")
        for i, array in enumerate(arrays):
            values = array.view("u4").reshape(groups, -1)
            packed[:, :values.shape[1], i] = values
        packed.tofile(stream, sep=" ", format="%u")
        stream.write("\n")

    for mode, n, backward in CASES:
        name = f"{mode}-{n}" if backward else f"{mode}-singular"
        op = "tile_lu" if mode == "lu" else "tile_ldlt"
        a = matrices(mode, n, backward, groups, rng)
        seed = rng.uniform(-1, 1, a.shape).astype("f")
        x = wp.array(a, requires_grad=backward)
        f = wp.zeros(a.shape, dtype=float, requires_grad=backward)
        p = wp.zeros((groups, n), dtype=int)
        info = wp.zeros(groups, dtype=int)
        kernel = program(mode, n, backward)
        selected.clear()
        previous = sys.getprofile()
        try:
            sys.setprofile(capture)
            with wp.Tape() as tape:
                wp.launch_tiled(kernel, dim=groups, inputs=[x], outputs=[f, p, info], block_dim=64)
        finally:
            sys.setprofile(previous)
        if selected != {(op, 0)}:
            raise ValueError(f"Unexpected overload {name} {selected}")
        fn = builtin_functions[op].overloads[0]
        params = ", ".join(f"{k}={types.type_repr(v)}" for k, v in fn.input_types.items())
        writer.writerow([name, "warp." + op, 0, str(fn.signature), params])
        factors = f.numpy().copy()
        swaps = p.numpy().copy()
        status = info.numpy().copy()
        if not np.isfinite(factors).all() or np.any((status == 0) != backward):
            raise ValueError(f"Unexpected factor status {name} {status[:8]}")
        print(name, file=stream)
        words(a, seed)
        outputs = [factors, swaps, status]
        if backward:
            tape.backward(grads={f: wp.array(seed)})
            grad = x.grad.numpy().copy()
            if not np.isfinite(grad).all() or not np.any(grad):
                raise ValueError(f"Invalid gradient {name}")
            if mode != "lu":
                i, j = np.tril_indices(n, -1) if mode == "upper" else np.triu_indices(n, 1)
                if np.any(grad[:, i, j]) or (n >= 4 and not np.all(swaps[6, :4] < 0)):
                    raise ValueError(f"Invalid triangle or coupled pivots {name}")
            outputs.append(grad)
        words(*outputs)
        print("Confirmed", name, "negative pivot codes", np.count_nonzero(swaps < 0), flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--manifest", type=Path, required=True)
    parser.add_argument("--lanes", type=int, default=512)
    parser.add_argument("--seed", type=int, default=4271963)
    args = parser.parse_args()
    if (wp.__version__ != "1.20.1" or sys.byteorder != "little" or not 0 <= args.seed < 2**32
            or not 512 <= args.lanes <= 1_000_000 or args.lanes % 64):
        parser.error("Use little-endian Warp 1.20.1, 512..1000000 lanes in groups of 64 and a uint32 seed")
    wp.config.cache_kernels = False
    with wp.ScopedDevice("cpu"), args.output.open("x", encoding="ascii") as stream, \
            args.manifest.open("x", encoding="ascii", newline="") as manifest:
        generate(args, stream, manifest)
