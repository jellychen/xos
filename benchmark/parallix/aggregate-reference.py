"""Resolve generic aggregate overloads with the original Warp CPU compiler and seeded Tape."""

import argparse
import csv
from pathlib import Path
import runpy
import sys

import numpy as np
import warp as wp
from warp._src import types
from warp._src.codegen import Adjoint
from warp._src.context import builtin_functions

LAYOUT = runpy.run_path(str(Path(__file__).with_name("aggregate-layout.py")))
SHAPES = LAYOUT["SHAPES"]
DTYPE = {k: wp.types.matrix(shape=shape, dtype=wp.float32) if len(shape) == 2
         else wp.types.vector(length=shape[0], dtype=wp.float32) if shape else wp.float32
         for k, shape in SHAPES.items()}
DTYPE.update(q=wp.quatf, t=wp.transformf, x=wp.spatial_vectorf)


def build(case):
    """Keep the native dispatcher in charge unless the catalog entry is explicitly requested."""
    name, ordinal, explicit, args, result = case
    registration = builtin_functions[name]
    op = registration.overloads[ordinal] if explicit else registration
    count = len(args)
    left, right, third = (DTYPE[k] for k in (args + "sss")[:3])
    target = DTYPE[result]

    @wp.kernel(module="unique", enable_backward=count > 0)
    def run(a: wp.array[left], b: wp.array[right], c: wp.array[third],
            d: wp.array[float], e: wp.array[float], f: wp.array[float], g: wp.array[float],
            out: wp.array[target]):
        i = wp.tid()
        if wp.static(name == "identity"):
            out[i] = wp.identity(n=5, dtype=wp.float32)
        elif wp.static(name == "matrix" and count == 6):
            out[i] = wp.static(op)(a[i], b[i], c[i], d[i], e[i], f[i], shape=(2, 3))
        elif wp.static(name == "vector"):
            out[i] = wp.static(op)(a[i], b[i], c[i], d[i], e[i], length=5)
        elif wp.static(name in ("transform_set_translation", "transform_set_rotation")):
            value = a[i]
            wp.static(op)(value, b[i])
            out[i] = value
        elif wp.static(count == 0):
            out[i] = wp.static(op)(dtype=wp.float32)
        elif wp.static(count == 1):
            out[i] = wp.static(op)(a[i])
        elif wp.static(count == 2):
            out[i] = wp.static(op)(a[i], b[i])
        elif wp.static(count == 3):
            out[i] = wp.static(op)(a[i], b[i], c[i])
        elif wp.static(count == 4):
            out[i] = wp.static(op)(a[i], b[i], c[i], d[i])
        else:
            out[i] = wp.static(op)(a[i], b[i], c[i], d[i], e[i], f[i], g[i])

    return run


def values(rng, lanes, kind, name, slot):
    """Mix dense random inputs with zero, pivot, tie, sign and transition cases."""
    shape = SHAPES[kind]
    data = rng.uniform(-2, 2, (lanes, *shape)).astype(np.float32)
    if slot < 0:
        data[data == 0] = 0.25
        return data
    if slot == 1 and name in ("div", "cw_div"):
        data[np.abs(data) < 0.125] = 0.125
        return data
    if slot == 1 and name in ("norm_huber", "norm_pseudo_huber", "smooth_normalize"):
        data[:] = np.abs(data) + 0.125
        data[:9] = 1
        return data
    data[0] = -0.0
    data[1] = 0.0
    data[2] = 1.0 if slot == 0 else -1.0
    if kind in ("q", "t"):
        data[3, -4:] = [0, -0.0, 0, 1]
        data[4, -4:] = [0.5, -0.5, 0.5, 0.5]
        data[5, -4:] = [-1, 0, 0, 0]
        data[6, -4:] = [-0.0, -0.0, 0.6, -0.8]
    if kind == "f" or (kind == "v" and name in ("norm_huber", "norm_pseudo_huber", "smooth_normalize")):
        data[3:9] = 0
        data[3:9, 0] = [1, -1, 1 - 2**-24, 1 + 2**-23, 2**-16, 128]
    if kind in ("m", "d", "a"):
        data[3] = np.eye(shape[0])
        data[4] = data[3, ::-1]
        data[5] = data[3]
        data[5, 0, 0] = -0.125
        data[6] = data[3]
        data[6, -1] = data[6, 0]
    return data


def evaluate(case, lanes, seed):
    """Pin the selected function by object identity while compiling, then execute its adjoint."""
    name, ordinal, explicit, args, result = case
    registration = builtin_functions[name]
    overloads = getattr(registration, "overloads", (registration,))
    selected = set()
    resolve = Adjoint.resolve_func.__code__

    def trace(frame, event, fn):
        if event == "return" and frame.f_code is resolve and fn is not None and fn.key == name:
            parent = fn.generic_parent if fn.generic_parent is not None else fn
            selected.add(next(i for i, entry in enumerate(overloads) if entry is parent))

    rng = np.random.default_rng([seed, ordinal, *name.encode("ascii")])
    inputs = [wp.array(values(rng, lanes, k, name, i), dtype=DTYPE[k], requires_grad=True)
              for i, k in enumerate(args)]
    output = wp.empty(lanes, dtype=DTYPE[result], requires_grad=bool(args))
    pad = wp.zeros(lanes, dtype=wp.float32)
    previous = sys.getprofile()
    try:
        sys.setprofile(trace)
        program = build(case)
        wp.load_module(module=program.module, device="cpu")
    finally:
        sys.setprofile(previous)
    if selected != {ordinal}:
        raise ValueError(f"Expected {name}#{ordinal}, selected {selected}")
    with wp.Tape() as tape:
        wp.launch(program, lanes, inputs=inputs + [pad] * (7 - len(args)), outputs=[output])
    columns = [*inputs]
    op = overloads[ordinal]
    if args:
        if not op.is_differentiable:
            raise ValueError(f"Unexpected derivative flag for {name}")
        weight = wp.array(values(rng, lanes, result, name, -1), dtype=DTYPE[result])
        tape.backward(grads={output: weight})
        columns.extend([weight, output, *(x.grad for x in inputs)])
    else:
        columns.append(output)
    words = np.column_stack([x.numpy().reshape(lanes, -1).view("<u4") for x in columns])
    params = ", ".join(f"{key}={types.type_repr(dtype)}" for key, dtype in op.input_types.items())
    return (name, ordinal, "explicit" if explicit else "ordinary", args or "-", result,
            str(op.signature), params), words


def check_removed():
    """The legacy matrix overload remains registered but must fail before launch."""
    try:
        program = build(("matrix", 0, False, "vqv", "a"))
        wp.load_module(module=program.module, device="cpu")
    except RuntimeError as error:
        if "removed in favor of `wp.transform_compose()`" in str(error):
            print("Rejected matrix(position, rotation, scale) as removed", flush=True)
            return
        raise
    raise ValueError("Warp accepted the removed matrix constructor")


def main():
    """Write typed CPU inputs, output seeds and all result words in program order."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", required=True, type=Path)
    parser.add_argument("--manifest", required=True, type=Path)
    parser.add_argument("--lanes", type=int, default=LAYOUT["FIXED"])
    parser.add_argument("--seed", type=int, default=LAYOUT["SEED"])
    args = parser.parse_args()
    if not 20 <= args.lanes <= 65536 or not 0 <= args.seed < 2**32:
        parser.error("Use 20..65536 lanes and a uint32 seed")
    if wp.__version__ != "1.20.1" or sys.byteorder != "little":
        raise RuntimeError("Requires little-endian Warp 1.20.1")
    wp.config.cache_kernels = False
    with wp.ScopedDevice("cpu"), args.output.open("x", encoding="ascii") as stream, \
            args.manifest.open("x", encoding="ascii", newline="") as table:
        check_removed()
        writer = csv.writer(table, lineterminator="\n")
        writer.writerow(["name", "ordinal", "selection", "arguments", "result", "signature", "inputs"])
        for case in LAYOUT["cases"]():
            entry, rows = evaluate(case, args.lanes, args.seed)
            writer.writerow(entry)
            print(*entry[:2], *entry[3:5], args.lanes, args.seed, file=stream)
            np.savetxt(stream, rows, fmt="%u")
            print("Confirmed", *entry[:5], rows.shape, flush=True)


if __name__ == "__main__":
    main()

