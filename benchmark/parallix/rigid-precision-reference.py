"""Generate typed rigid programs, output words and all input adjoints using Warp CPU."""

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

LAYOUT = runpy.run_path(str(Path(__file__).with_name("rigid-precision-layout.py")))


def kernel(name, args, result, mapping):
    """Build one kernel per signature so unused arguments cannot mask a wrong derivative."""
    op = builtin_functions[name]
    left = mapping[args[0]]
    right = mapping[args[1]] if len(args) >= 2 else mapping["s"]
    third = mapping[args[2]] if len(args) == 3 else mapping["s"]
    target = mapping[result]
    count = len(args)

    @wp.kernel(module="unique", enable_backward=result != "p")
    def run(a: wp.array[left], b: wp.array[right], t: wp.array[third], out: wp.array[target]):
        i = wp.tid()
        if wp.static(result == "p"):
            out[i] = wp.uint32(wp.static(op)(a[i]))
        elif wp.static(name == "transform_set_translation" or name == "transform_set_rotation"):
            value = a[i]
            wp.static(op)(value, b[i])
            out[i] = value
        elif wp.static(count == 1):
            out[i] = wp.static(op)(a[i])
        elif wp.static(count == 2):
            out[i] = wp.static(op)(a[i], b[i])
        else:
            out[i] = wp.static(op)(a[i], b[i], t[i])

    return run


def data(rng, n, kind, fmt, name, index):
    """Exercise independent coordinates, signed zeros, tiny norms and nonunit rotations."""
    width = LAYOUT["WIDTH"][kind]
    shape = (n, 4, 4) if kind == "a" else (n, 3, 3) if kind == "m" else (n,) if kind == "s" else (n, width)
    value = rng.uniform(-2, 2, shape).astype(fmt)
    # Lane 2142 of seed 3826497157 separates (2*x)*g from 2*(x*g) in half precision.
    regression = fmt == "<f2" and name == "length_sq" and n == LAYOUT["FIXED"]
    if index < 0:
        value[value == 0] = 0.5
        if regression:
            value.view("<u2")[11] = 39256
        return value
    if index == 1 and name in ("div", "div_approx"):
        value[np.abs(value) < 0.125] = 0.125
        return value
    value[:2] = 0.0
    value[0] = -0.0
    value[2] = 1.0 if index == 0 else -1.0
    if kind in ("q", "t"):
        value[3, -4:] = [-0., 0., -0., 1.]
        value[4, -4:] = [0.5, -0.5, 0.5, 0.5]
        value[5, -4:] = [1., 0., 0., 0.]
        value[6, -4:] = [0., 0., -0.6, -0.8]
        if name in ("isfinite", "isnan", "isinf"):
            for i in range(4):
                value[7 + 3 * i:10 + 3 * i, i] = [np.inf, -np.inf, np.nan]
            value[19, :] = [np.nan, np.inf, -np.inf, 0.]
        if name in ("length", "normalize", "length_sq"):
            value[7] = [2.**-24, 0., 0., -0.]
            value[8] = [512, -128, 0., -0.]
            value[9] = [2.**-14, -2.**-14, 0., 2.**-14]
            value[10] = [0.5, 2.**-10, -2.**-10, 0.]
            if regression:
                value.view("<u2")[11] = [14584, 48451, 15513, 41614]
    if kind == "a":
        value[3] = np.eye(4)
        value[4, :, 3] = [2, 3, 4, 5]
        value[5, 3] = 0
    if name in ("quat_from_matrix", "transform_from_matrix"):
        # Preserve unrelated translation and homogeneous entries. Exercise all
        # four pivots, strict diagonal ties, trace zero and both neighbors.
        for i, diagonal in enumerate(((1, 1, 1), (1, -1, -1), (-1, 1, -1), (-1, -1, 1),
                                      (-1, -1, -1), (-1, 0, 0), (0, -1, 0), (0, 0, -1),
                                      (1, -1, 0), (0.25, 0.75, -1)), 3):
            value[i, :3, :3] = np.diag(diagonal)
        for i, diagonal in enumerate(([-1, -1, -1], [0, 0, -1], [1, -1, 0], [1, -1, 0]), 13):
            value[i, range(3), range(3)] = diagonal
        value[15, 2, 2] = np.finfo(fmt).eps
        value[16, 2, 2] = -np.finfo(fmt).eps
        value[17, :3, :3] = [[0, -1, 0], [1, 0, 0], [0, 0, 1]]
        value[18, :3, :3] = [[1, 0.3, 0], [0, -2, 0.1], [0, 0, 0.25]]
        if kind == "a":
            value[19, :3, :3] = value[18, :3, :3]
    return value


def evaluate(case, lanes, seed):
    """Record only overloads actually selected during compilation and executed with Tape."""
    label, precision, name, args, result = case
    suffix = {16: "h", 32: "f", 64: "d"}[precision]
    fmt = f"<f{precision // 8}"
    mapping = {k: getattr(wp, key + suffix) for k, key in
               (("q", "quat"), ("t", "transform"), ("v", "vec3"), ("m", "mat33"), ("a", "mat44"))}
    mapping.update(s=getattr(wp, f"float{precision}"), p=wp.uint32)
    rng = np.random.default_rng([seed, precision, *label.encode("ascii")])
    args_in = [wp.array(data(rng, lanes, k, fmt, name, j), dtype=mapping[k], requires_grad=result != "p")
               for j, k in enumerate(args)]
    pad = wp.zeros(lanes, dtype=mapping["s"])
    output = wp.empty(lanes, dtype=mapping[result], requires_grad=result != "p")
    selected = set()
    resolve = Adjoint.resolve_func.__code__

    def record(frame, event, fn):
        if event == "return" and frame.f_code is resolve and fn is not None and fn.key == name:
            registration = builtin_functions[name]
            overloads = getattr(registration, "overloads", (registration,))
            selected.add(next(i for i, entry in enumerate(overloads) if entry is fn))

    previous = sys.getprofile()
    try:
        sys.setprofile(record)
        run = kernel(name, args, result, mapping)
        with wp.Tape() as tape:
            wp.launch(run, dim=lanes, inputs=args_in + [pad] * (3 - len(args)), outputs=[output])
    finally:
        sys.setprofile(previous)
    if len(selected) != 1:
        raise ValueError(f"Unexpected resolution for {label}: {sorted(selected)}")
    ordinal, = selected
    registration = builtin_functions[name]
    op = getattr(registration, "overloads", (registration,))[ordinal]
    if bool(op.is_differentiable) != (result != "p"):
        raise ValueError(f"Unexpected derivative flag for {label}")
    columns = [*args_in]
    if result != "p":
        cotangent = wp.array(data(rng, lanes, result, fmt, name, -1), dtype=mapping[result])
        tape.backward(grads={output: cotangent})
        columns.extend([cotangent, output, *(a.grad for a in args_in)])
    else:
        columns.append(output)
    words = np.column_stack([a.numpy().reshape(lanes, -1).view("<u2" if precision == 16 and a.dtype != wp.uint32
                                                            else "<u4") for a in columns])
    if words.shape != (lanes, sum(LAYOUT["widths"](precision, args, result))):
        raise ValueError(f"Incorrect typed layout for {label}")
    signature = re.sub(r" at 0x[0-9a-fA-F]+", "", str(op.signature))
    parameters = ", ".join(f"{k}={types.type_repr(v)}" for k, v in op.input_types.items())
    return (label, "warp." + name, ordinal, signature, parameters), words


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", required=True, type=Path)
    parser.add_argument("--manifest", required=True, type=Path)
    parser.add_argument("--lanes", type=int, default=LAYOUT["FIXED"])
    parser.add_argument("--seed", type=int, default=LAYOUT["SEED"])
    parser.add_argument("--precision", type=int, choices=(16, 32, 64))
    args = parser.parse_args()
    if not 20 <= args.lanes <= 65536 or not 0 <= args.seed < 2**32:
        parser.error("Use 20..65536 lanes and a uint32 seed")
    if wp.__version__ != "1.20.1" or sys.byteorder != "little":
        raise RuntimeError("Requires little-endian Warp 1.20.1")
    wp.config.cache_kernels = False
    with wp.ScopedDevice("cpu"), args.output.open("x", encoding="ascii") as stream, \
            args.manifest.open("x", encoding="ascii", newline="") as table:
        writer = csv.writer(table)
        writer.writerow(["label", "symbol", "ordinal", "signature", "inputs"])
        for case in LAYOUT["programs"]():
            if args.precision and case[1] != args.precision:
                continue
            entry, rows = evaluate(case, args.lanes, args.seed)
            writer.writerow(entry)
            print(*case[1:], args.lanes, args.seed, file=stream)
            np.savetxt(stream, rows, fmt="%u")
            print("Confirmed", *entry[:3], rows.shape, flush=True)


if __name__ == "__main__":
    main()

