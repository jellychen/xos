"""Probe the CPU reverse paths of Warp's indexed and segmented atomic reductions."""

import argparse
import csv
from pathlib import Path
import runpy
import subprocess
import sys

import numpy as np
import warp as wp
from warp._src.codegen import Adjoint
from warp._src.context import builtin_functions, pack_arg

HERE = Path(__file__).resolve().parent
LAYOUT = runpy.run_path(str(HERE / "atomic-adjoint-layout.py"))
FAMILIES = ("indexedarray", "fabricarray", "indexedfabricarray")
LANES = LAYOUT["LANES"]


def cases(family, operation):
    """Select concrete signatures from the independently audited forward manifest."""
    with (HERE / "warp-samples.csv").open(encoding="utf-8") as source:
        for entry in csv.DictReader(source):
            if entry["symbol"] != "warp." + operation or not entry["inputs"].startswith(f"arr={family}("):
                continue
            label = entry["label"].split(".")[1]
            rank = 2 if label == "rows" else int(label[-1]) if label.startswith("rank") else 1
            yield int(entry["ordinal"]), rank, label if rank == 1 else "int32"


def program(family, rank, dtype, operation, explicit=None):
    """Include a non-atomic control path in the very same backward kernel."""
    array = getattr(wp, family)
    idx_type = getattr(wp, dtype)
    op = (getattr(wp, operation) if explicit is None
          else builtin_functions[operation].overloads[explicit])

    @wp.kernel(module="unique")
    def run(x: wp.array[float], dest: array(dtype=wp.float32, ndim=rank), old: wp.array[float]):
        t = wp.tid()
        i = idx_type(t)
        if wp.static(rank == 1):
            before = wp.static(op)(dest, i, x[t] * 2.0)
        elif wp.static(rank == 2):
            before = wp.static(op)(dest, i, 0, x[t] * 2.0)
        elif wp.static(rank == 3):
            before = wp.static(op)(dest, i, 0, 0, x[t] * 2.0)
        else:
            before = wp.static(op)(dest, i, 0, 0, 0, x[t] * 2.0)
        old[t] = before + x[t] * 3.0

    return run


def check_backward(kernel, family, rank):
    """Test Tape separately from an explicit reverse pass with no destination adjoint."""
    indices = wp.array(np.arange(LANES - 1, -1, -1, dtype=np.int32))
    x = wp.array(np.arange(1, LANES + 1, dtype=np.float32), requires_grad=True)
    old = wp.zeros_like(x, requires_grad=True)
    shape = (LANES,) + (1,) * (rank - 1)
    if family == "indexedarray":
        data = wp.full(shape, 2., dtype=wp.float32, requires_grad=True)
        view = wp.indexedarray(data, [indices] + [None] * (rank - 1))
    else:
        fabric = runpy.run_path(str(HERE / "fabric-reference.py"))["fabric"]
        data = wp.full(LANES * 3, 2., dtype=wp.float32, requires_grad=True)
        view, owners = fabric(data, rank == 2)
        if family == "indexedfabricarray":
            view = wp.indexedfabricarray(view, indices)
    with wp.Tape() as tape:
        wp.launch(kernel, dim=LANES, inputs=[x, view], outputs=[old])
    np.testing.assert_array_equal(old.numpy(), 2. + x.numpy() * 3.)
    try:
        tape.backward(grads={old: wp.full_like(old, 3.), data: wp.full_like(data, 5.)})
    except AttributeError as error:
        if f"'{family}' object has no attribute 'grad'" not in str(error):
            raise
    else:
        raise RuntimeError("Tape accepted a view, recheck the current reverse implementation")
    # A dense adjoint descriptor cannot stand in for an indexed or segmented
    # native argument. Only launch with a matching typed null descriptor.
    annotation = kernel.adj.args[1].type
    empty = pack_arg(kernel, annotation, "dest", None, "cpu", adjoint=True)
    if type(empty) is not type(view.__ctype__()):
        raise RuntimeError("Incompatible Warp view adjoint type")
    for old_seed in (0., 3., -7.):
        dx = wp.zeros_like(x)
        wp.launch(kernel, dim=LANES, inputs=[x, view], outputs=[old], adjoint=True,
                  adj_inputs=[dx, None], adj_outputs=[wp.full_like(old, old_seed)])
        np.testing.assert_array_equal(dx.numpy().view("u4"), np.full(LANES, 3. * old_seed, "f").view("u4"))


def check(family, operation, explicit):
    """Check each registered signature independently, including compiler selection."""
    wp.init()
    wp.config.cache_kernels = False
    targets = set()

    def capture(frame, event, fn):
        if event == "return" and frame.f_code is Adjoint.resolve_func.__code__ and fn and fn.key in LAYOUT["OPS"]:
            targets.add((fn.key, builtin_functions[fn.key].overloads.index(fn)))

    ordinal = 20 + 12 * FAMILIES.index(family)
    selected = [(ordinal, 1, "int32")] if explicit else cases(family, operation)
    for ordinal, rank, dtype in selected:
        kernel = program(family, rank, dtype, operation, ordinal if explicit else None)
        targets.clear()
        previous = sys.getprofile()
        try:
            sys.setprofile(capture)
            wp.load_module(module=kernel.module, device="cpu")
        except Exception as error:
            if operation in LAYOUT["OPS"][:2] or "CPU kernel build failed" not in str(error):
                raise
            result = "compile_error"
        else:
            if operation not in LAYOUT["OPS"][:2]:
                raise RuntimeError("Extrema compiled, recheck the current reverse implementation")
            result = "tape_missing_grad null_destination_control_passed"
        finally:
            sys.setprofile(previous)
        if targets != {(operation, ordinal)}:
            raise RuntimeError(f"Incorrect overload for {family} {operation} {ordinal}: {targets}")
        if result != "compile_error":
            check_backward(kernel, family, rank)
        print("Observed", family, operation, ordinal, rank, dtype, result, flush=True)


def main():
    if wp.__version__ != "1.20.1":
        raise RuntimeError("Use warp-lang 1.20.1 for the reference")
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--case", nargs=2, help=argparse.SUPPRESS)
    parser.add_argument("--explicit", action="store_true",
                        help="Probe the six explicitly selected rank-one generic view extrema")
    args = parser.parse_args()
    if args.case:
        with wp.ScopedDevice("cpu"):
            check(*args.case, args.explicit)
        return

    # Capture native diagnostics separately for each operation and view family.
    count = 0
    for family in FAMILIES:
        operations = LAYOUT["OPS"][2:] if args.explicit else LAYOUT["OPS"]
        for operation in operations:
            flags = ["--explicit"] if args.explicit else []
            result = subprocess.run([sys.executable, "-I", "-u", str(Path(__file__).resolve()), *flags,
                                     "--case", family, operation], capture_output=True, text=True)
            rows = [line for line in result.stdout.splitlines() if line.startswith("Observed ")]
            expected = 1 if args.explicit else 11 if family == "indexedarray" else 9
            extrema = operation in LAYOUT["OPS"][2:]
            if (result.returncode or len(rows) != expected or
                    (extrema and (result.stderr.count(f"no member named 'data' in 'wp::{family}_t<float>'") < expected
                                  or result.stderr.count(f"wp::adj_{operation}<wp::{family}_t") < expected))):
                print(result.stdout, result.stderr, file=sys.stderr)
                raise RuntimeError(f"Unexpected CPU diagnostics for {family} {operation}")
            print("\n".join(rows), flush=True)
            count += len(rows)
    print(f"Observed {count} reverse signatures in Warp CPU only")


if __name__ == "__main__":
    main()
