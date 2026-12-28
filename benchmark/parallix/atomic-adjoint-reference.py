"""Generate original Warp CPU atomic gradients over shared and uncontended destinations."""

import argparse
from pathlib import Path
import runpy
import sys

import numpy as np
import warp as wp
from warp._src.codegen import Adjoint
from warp._src.context import builtin_functions


LAYOUT = runpy.run_path(str(Path(__file__).with_name("atomic-adjoint-layout.py")))
LANES, UNIQUE = LAYOUT["LANES"], LAYOUT["UNIQUE"]


def program(rank, index, name):
    """Send the previous value to an independently seeded output."""

    @wp.kernel(module="unique")
    def run(x: wp.array[float], coords: wp.array2d[index],
            dest: wp.array(dtype=wp.float32, ndim=rank), old: wp.array[float]):
        t = wp.tid()
        value = x[t] * 2.0
        if wp.static(name == "atomic_add"):
            if wp.static(rank == 1):
                old[t] = wp.atomic_add(dest, coords[t, 0], value)
            elif wp.static(rank == 2):
                old[t] = wp.atomic_add(dest, coords[t, 0], coords[t, 1], value)
            elif wp.static(rank == 3):
                old[t] = wp.atomic_add(dest, coords[t, 0], coords[t, 1], coords[t, 2], value)
            elif wp.static(rank == 4):
                old[t] = wp.atomic_add(dest, coords[t, 0], coords[t, 1], coords[t, 2], coords[t, 3], value)
        elif wp.static(name == "atomic_sub"):
            if wp.static(rank == 1):
                old[t] = wp.atomic_sub(dest, coords[t, 0], value)
            elif wp.static(rank == 2):
                old[t] = wp.atomic_sub(dest, coords[t, 0], coords[t, 1], value)
            elif wp.static(rank == 3):
                old[t] = wp.atomic_sub(dest, coords[t, 0], coords[t, 1], coords[t, 2], value)
            elif wp.static(rank == 4):
                old[t] = wp.atomic_sub(dest, coords[t, 0], coords[t, 1], coords[t, 2], coords[t, 3], value)
        elif wp.static(name == "atomic_min"):
            if wp.static(rank == 1):
                old[t] = wp.atomic_min(dest, coords[t, 0], value)
            elif wp.static(rank == 2):
                old[t] = wp.atomic_min(dest, coords[t, 0], coords[t, 1], value)
            elif wp.static(rank == 3):
                old[t] = wp.atomic_min(dest, coords[t, 0], coords[t, 1], coords[t, 2], value)
            elif wp.static(rank == 4):
                old[t] = wp.atomic_min(dest, coords[t, 0], coords[t, 1], coords[t, 2], coords[t, 3], value)
        elif wp.static(name == "atomic_max"):
            if wp.static(rank == 1):
                old[t] = wp.atomic_max(dest, coords[t, 0], value)
            elif wp.static(rank == 2):
                old[t] = wp.atomic_max(dest, coords[t, 0], coords[t, 1], value)
            elif wp.static(rank == 3):
                old[t] = wp.atomic_max(dest, coords[t, 0], coords[t, 1], coords[t, 2], value)
            elif wp.static(rank == 4):
                old[t] = wp.atomic_max(dest, coords[t, 0], coords[t, 1], coords[t, 2], coords[t, 3], value)

    return run


def generate(stream, check):
    """Compare argument gradients in the presence of ties, holes and partial thread groups."""
    rng = np.random.default_rng(381889)
    direct = LAYOUT["registrations"]()
    targets = set()

    def capture(frame, event, fn):
        if event == "return" and frame.f_code is Adjoint.resolve_func.__code__ and fn is not None and fn.key in LAYOUT["OPS"]:
            targets.add((fn.key, builtin_functions[fn.key].overloads.index(fn)))

    for label, rank, operation, count in LAYOUT["groups"]():
        dtype = "int32" if label.startswith("rank") else label
        index = getattr(wp, dtype)
        shape = (LANES,) + (2,) * (rank - 1)
        lanes = np.arange(LANES, dtype=np.int64)
        # The first sixteen addresses are disjoint. All others have three writers.
        row = np.where(lanes < UNIQUE, lanes, UNIQUE + (lanes - UNIQUE) // 3)
        axes = [row] + [(row >> axis) & 1 for axis in range(rank - 1)]
        offsets = np.ravel_multi_index(axes, shape)
        coordinates = np.column_stack(axes)
        if dtype.startswith("int"):
            coordinates[1::2] -= shape
        inputs = rng.integers(-16, 17, LANES).astype("f") / 8.0
        initial = rng.integers(-32, 33, count).astype("f") / 8.0
        seed = rng.integers(-16, 17, count).astype("f") / 4.0
        inputs[UNIQUE:UNIQUE + 6] = [2., 2., -2., -2., -2., 2.]
        initial[offsets[UNIQUE:UNIQUE + 6]] = 0.
        seed[offsets[UNIQUE:UNIQUE + 6]] = 1.5
        if operation in ("atomic_min", "atomic_max"):
            # Both NaN payloads must match the final slot as must either signed zero.
            initial.view("u4")[offsets[:7]] = [0x7fc00055, 0, 0x80000000, 0x7f800000, 0xff800000, 0x7fc00033, 0x40000000]
            inputs.view("u4")[:7] = [0x7fc00123, 0x80000000, 0, 0x7f800000, 0xff800000, 0x40000000, 0x7fc00567]
            seed[offsets[:7]] = 1.25
        x = wp.array(inputs, copy=True, requires_grad=True)
        indices = wp.array(coordinates.astype(dtype))
        dest = wp.array(initial.reshape(shape), copy=True, requires_grad=True)
        old = wp.zeros_like(x, requires_grad=True)
        kernel = program(rank, index, operation)
        targets.clear()
        previous = sys.getprofile()
        try:
            if check:
                sys.setprofile(capture)
            with wp.Tape() as tape:
                wp.launch(kernel, dim=LANES, inputs=[x, indices, dest], outputs=[old])
        finally:
            sys.setprofile(previous)
        if check and targets != {(operation, direct[label, operation])}:
            raise ValueError(f"Incorrect registration for {label} {operation}: {targets}")
        tape.backward(grads={dest: wp.array(seed.reshape(shape)), old: wp.full_like(old, 19.)})
        if not np.array_equal(dest.grad.numpy().reshape(-1), seed):
            raise ValueError("Changed destination cotangent")
        if not np.any(x.grad.numpy()) or not np.isfinite(x.grad.numpy()).all():
            raise ValueError("Invalid operand derivative")
        # Intermediate old words under contention can depend on execution order.
        table = np.column_stack((coordinates.astype("u4"), inputs.view("u4"), seed[offsets].view("u4")))
        data = [table.flatten(), initial.view("u4"), old.numpy()[:UNIQUE].view("u4"),
                dest.numpy().reshape(-1).view("u4"), x.grad.numpy().view("u4")]
        print(" ".join(map(str, np.concatenate(data))), file=stream)
    if check:
        print(f"Confirmed {len(direct)} direct atomic reverse registrations")


def main():
    """Write reproducible fixtures outside the Warp compilation cache."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, default=Path(__file__).with_suffix(".txt"))
    parser.add_argument("--check-overloads", action="store_true")
    args = parser.parse_args()
    if wp.__version__ != "1.20.1" or sys.byteorder != "little":
        parser.error("Use a little-endian system with warp-lang 1.20.1")
    if args.check_overloads:
        wp.config.cache_kernels = False
    with wp.ScopedDevice("cpu"), args.output.open("w", encoding="ascii") as stream:
        generate(stream, args.check_overloads)


if __name__ == "__main__":
    main()
