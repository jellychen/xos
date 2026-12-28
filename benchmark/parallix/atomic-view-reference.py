"""Run typed atomic view adjoints using Warp 1.20.1 CPU launch commands."""

import argparse
from pathlib import Path
import runpy
import sys

import numpy as np
import warp as wp
from warp._src.codegen import Adjoint
from warp._src.context import builtin_functions, pack_arg

HERE = Path(__file__).resolve().parent
LAYOUT = runpy.run_path(str(HERE / "atomic-view-layout.py"))
FABRIC = runpy.run_path(str(HERE / "fabric-reference.py"))
LANES, UNIQUE = LAYOUT["LANES"], LAYOUT["UNIQUE"]


def program(family, rank, index, name):
    """Keep a dense nonzero control and a view update in the same generated backward kernel."""
    view = getattr(wp, family)
    op = getattr(wp, name)

    @wp.kernel(module="unique")
    def run(x: wp.array[float], coords: wp.array2d[index], dest: view(dtype=wp.float32, ndim=rank),
            control: wp.array[float], old: wp.array[float]):
        t = wp.tid()
        value = x[t] * 2.0
        if wp.static(rank == 1):
            old[t] = wp.static(op)(dest, coords[t, 0], value)
        elif wp.static(rank == 2):
            old[t] = wp.static(op)(dest, coords[t, 0], coords[t, 1], value)
        elif wp.static(rank == 3):
            old[t] = wp.static(op)(dest, coords[t, 0], coords[t, 1], coords[t, 2], value)
        else:
            old[t] = wp.static(op)(dest, coords[t, 0], coords[t, 1], coords[t, 2], coords[t, 3], value)
        wp.atomic_add(control, t, x[t] * 3.0)

    return run


def view_of(data, order, family, rank):
    """Keep every array of row pointers and row lengths live through the reverse dispatch."""
    if family == "indexedarray":
        return wp.indexedarray(data, [order] + [None] * (rank - 1)), [data, order]
    array, owners = FABRIC["fabric"](data, rank == 2)
    if family == "indexedfabricarray":
        return wp.indexedfabricarray(array, order), [array, order, *owners]
    return array, owners


def evaluate(case, seed):
    """Check typed launch arguments and compare isolated and mixed contributions."""
    label, family, key, rank, op, ordinal, size = case
    index = wp.int32 if rank > 1 else getattr(wp, key)
    kernel = program(family, rank, index, op)
    selected = set()

    def record(frame, event, fn):
        if event == "return" and frame.f_code is Adjoint.resolve_func.__code__ and fn and fn.key in LAYOUT["OPS"]:
            selected.add((fn.key, builtin_functions[fn.key].overloads.index(fn)))

    previous = sys.getprofile()
    try:
        sys.setprofile(record)
        wp.load_module(module=kernel.module, device="cpu")
    finally:
        sys.setprofile(previous)
    if selected != {(op, ordinal), ("atomic_add", 1)}:
        raise ValueError(f"Unexpected Warp registrations for {label}: {selected}")

    # The first 16 addresses are disjoint. The rest have three writers each.
    rng = np.random.default_rng([seed, *label.encode("ascii")])
    lanes = np.arange(LANES, dtype="i4")
    row = np.where(lanes < UNIQUE, lanes, UNIQUE + (lanes - UNIQUE) // 3)
    perm = (lanes * 17 + 9) % LANES
    order = wp.array(perm)
    shape = (size,)
    axes = [row]
    if family == "indexedarray":
        axes.extend((row >> d) & 1 for d in range(rank - 1))
        shape = (LANES,) + (2,) * (rank - 1)
    elif rank == 2:
        axes.append((row if family == "fabricarray" else perm[row]) % 3)
    coords = np.column_stack(axes)
    indices = wp.array(coords, dtype=index)
    initial = rng.integers(-63, 64, size).astype("f") / 16
    seeds = (rng.integers(-63, 64, size) * 2 + 1).astype("f") / 16
    x = wp.array((rng.integers(-31, 32, LANES) * 2 + 1).astype("f") / 16)
    storage, gradients = wp.array(initial.reshape(shape).copy()), wp.array(seeds.reshape(shape).copy())
    dest, owners = view_of(storage, order, family, rank)
    weights, grad_owners = view_of(gradients, order, family, rank)
    old, control = wp.zeros_like(x), wp.zeros_like(x)
    wp.launch(kernel, dim=LANES, inputs=[x, indices, dest, control], outputs=[old])
    after = storage.numpy().copy().reshape(-1)
    # Read the actual gradient view through the same addressing operation with
    # a zero increment. Every affected cell contains a nonzero exact fraction.
    echo = wp.zeros_like(x)
    wp.launch(kernel, dim=LANES, inputs=[wp.zeros_like(x), indices, weights, wp.zeros_like(x)], outputs=[echo])
    if np.any(echo.numpy() == 0.) or not np.all(np.isfinite(echo.numpy())):
        raise ValueError("Missing view cotangent")
    np.testing.assert_array_equal(gradients.numpy().reshape(-1), seeds)
    np.testing.assert_array_equal(control.numpy(), x.numpy() * 3)

    # Tape cannot get the view's grad. Use a CPU launch command outside graph
    # capture with the exact native view type, never a dense substitute.
    annotation = kernel.adj.args[2].type
    typed = pack_arg(kernel, annotation, "dest", weights, "cpu")
    empty = pack_arg(kernel, annotation, "dest", None, "cpu", adjoint=True)
    if type(typed) is not type(empty) or type(typed) is not type(dest.__ctype__()):
        raise ValueError("Warp adjoint view layout changed")
    observed = []
    for live in (False, True):
        dx = wp.zeros_like(x)
        direct = echo if live else wp.zeros_like(x)
        old_seed = wp.array(echo.numpy() * (-5. if live else 7.))
        command = wp.launch(kernel, dim=LANES, inputs=[x, indices, dest, control], outputs=[old],
                            adjoint=True, adj_inputs=[dx, None, None, direct], adj_outputs=[old_seed],
                            record_cmd=True)
        command.set_param_at_index_from_ctype(2, typed, adjoint=True)
        command.launch()
        observed.append(dx.numpy().copy())
        np.testing.assert_array_equal(storage.numpy().reshape(-1), after)
        np.testing.assert_array_equal(gradients.numpy().reshape(-1), seeds)
    np.testing.assert_array_equal(observed[1] - observed[0], echo.numpy() * 3.)
    table = np.column_stack((coords.astype("u4"), x.numpy().view("u4")))
    inputs = [table.flatten(), initial.view("u4"), seeds.view("u4")]
    outputs = [old.numpy()[:UNIQUE], after, control.numpy(), echo.numpy(), *observed]
    words = np.concatenate([*inputs, *(r.view("u4") for r in outputs)])
    if len(words) != sum(LAYOUT["widths"](rank, size)):
        raise ValueError("Changed view fixture layout")
    print(f"Confirmed {label} registration {ordinal}, {np.count_nonzero(observed[0])} nonzero isolated "
          f"and {np.count_nonzero(observed[1])} nonzero mixed gradients", flush=True)
    return words


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--seed", type=int, default=LAYOUT["SEED"])
    args = parser.parse_args()
    if wp.__version__ != "1.20.1" or sys.byteorder != "little" or not 0 <= args.seed < 2**32:
        parser.error("Requires little-endian Warp 1.20.1 and a uint32 seed")
    wp.config.cache_kernels = False
    with wp.ScopedDevice("cpu"), args.output.open("x", encoding="ascii") as stream:
        for case in LAYOUT["programs"]():
            words = evaluate(case, args.seed)
            print(case[0], args.seed, *words, file=stream)


if __name__ == "__main__":
    main()

