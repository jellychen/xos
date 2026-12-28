"""Compare typed integer scalar and vector adjoints at the Warp CPU array boundary."""

import argparse
import csv
from pathlib import Path
import runpy
import sys

import numpy as np
import warp as wp
from warp._src.codegen import Adjoint
from warp._src.context import builtin_functions


HERE = Path(__file__).resolve().parent
LAYOUT = runpy.run_path(str(HERE / "integer-adjoint-layout.py"))
LANES = 37


def program(name, types, output):
    """Keep one operation per kernel so its adjoint and type selection are unambiguous."""
    arity = len(types)
    left, right, third = [*types, wp.int32, wp.int32][:3]

    @wp.kernel(module="unique")
    def run(a: wp.array[left], b: wp.array[right], c: wp.array[third], out: wp.array[output]):
        i = wp.tid()
        if wp.static(name == "add"):
            out[i] = a[i] + b[i]
        elif wp.static(name == "sub"):
            out[i] = a[i] - b[i]
        elif wp.static(name == "mul"):
            out[i] = a[i] * b[i]
        elif wp.static(name == "div"):
            out[i] = a[i] / b[i]
        elif wp.static(name == "mod"):
            out[i] = a[i] % b[i]
        elif wp.static(name == "pos"):
            out[i] = +a[i]
        elif wp.static(name == "neg"):
            out[i] = -a[i]
        elif wp.static(name == "abs"):
            out[i] = wp.abs(a[i])
        elif wp.static(name == "min" and arity == 1):
            out[i] = wp.min(a[i])
        elif wp.static(name == "max" and arity == 1):
            out[i] = wp.max(a[i])
        elif wp.static(name == "min"):
            out[i] = wp.min(a[i], b[i])
        elif wp.static(name == "max"):
            out[i] = wp.max(a[i], b[i])
        elif wp.static(name == "clamp"):
            out[i] = wp.clamp(a[i], b[i], c[i])
        elif wp.static(name == "where"):
            out[i] = wp.where(a[i], b[i], c[i])
        elif wp.static(name == "cw_mul"):
            out[i] = wp.cw_mul(a[i], b[i])
        elif wp.static(name == "cw_div"):
            out[i] = wp.cw_div(a[i], b[i])
        elif wp.static(name == "cross"):
            out[i] = wp.cross(a[i], b[i])
        elif wp.static(name == "dot"):
            out[i] = wp.dot(a[i], b[i])
        elif wp.static(name == "length_sq"):
            out[i] = wp.length_sq(a[i])

    return run


def mixed(dtype):
    """Check that integer control flow preserves the gradients of both floating branches."""
    @wp.kernel(module="unique")
    def run(x: wp.array[dtype], a: wp.array[float], b: wp.array[float], out: wp.array[float],
            converted: wp.array[wp.uint32], back: wp.array[float]):
        i = wp.tid()
        out[i] = wp.where(x[i], a[i], b[i]) * a[i] + float(x[i]) * b[i]
        converted[i] = wp.uint32(a[i])
        back[i] = float(wp.uint32(a[i])) + a[i] * 2.0

    return run


def words(x):
    """Zero-extend short words and preserve both halves of wide integer payloads."""
    data = np.ascontiguousarray(x).reshape(LANES, -1)
    size = data.dtype.itemsize
    raw = data.view(f"<u{size}")
    return raw.astype("<u4") if size < 4 else raw.view("<u4")


def controls(rng, x, dtype):
    """Use independent Tape seeds for the mixed branch, cast and round trip."""
    a = wp.array(rng.integers(1, 32, LANES).astype("f") / 4, requires_grad=True)
    b = wp.array(rng.integers(-32, 33, LANES).astype("f") / 4, requires_grad=True)
    seed = rng.choice(np.array([-2.0, -1.0, 0.5, 1.0, 2.0], dtype="f"), LANES)
    results = [wp.zeros(LANES, dtype=t, requires_grad=True) for t in (wp.float32, wp.uint32, wp.float32)]
    with wp.Tape() as tape:
        wp.launch(mixed(dtype), dim=LANES, inputs=[x, a, b], outputs=results)
    gradients = []
    for i, result in enumerate(results):
        tape.zero()
        weight = wp.ones_like(result) if i == 1 else wp.array(seed)
        tape.backward(grads={result: weight})
        if i == 0:
            gradients.extend(words(arg.grad.numpy().copy()) for arg in (x, a, b))
        else:
            if not np.array_equal(a.grad.numpy(), np.zeros(LANES) if i == 1 else seed * 2):
                raise ValueError("Unexpected float to integer cast derivative")
            gradients.append(words(a.grad.numpy().copy()))
    return [words(a.numpy()), words(b.numpy()), words(seed)], [words(y.numpy()) for y in results], gradients


def generate(stream, check):
    """Run independent integer VJPs and match the actual compiler choices to the forward samples."""
    rng = np.random.default_rng(37461529)
    placeholders = wp.zeros(LANES, dtype=wp.int32)
    layouts = dict(LAYOUT["shapes"]())
    with (HERE / "warp-samples.csv").open(encoding="utf-8") as source:
        base = list(csv.DictReader(source))
    chosen = set()
    current = set()

    def capture(frame, event, fn):
        if event == "return" and frame.f_code is Adjoint.resolve_func.__code__ and fn is not None and fn.key == name:
            current.add((fn.key, builtin_functions[fn.key].overloads.index(fn)))

    for kind, width, label in LAYOUT["blocks"]():
        dtype = getattr(wp, kind)
        vector = wp.types.vector(length=width, dtype=dtype) if width > 1 else dtype
        # Signed operations, including reverse intermediate products, stay bounded.
        shape = (LANES, width) if width > 1 else (LANES,)
        signed = kind.startswith("int")
        x = rng.integers(-4 if signed else 0, 5, shape, dtype=kind)
        y = rng.integers(-4 if signed else 1, 5, shape, dtype=kind)
        y[y == 0] = 1
        s = rng.integers(4, 6, LANES, dtype=kind)
        x[0] = 0
        x[1] = y[1]
        x[2] = -1 if signed else 3
        seed = rng.integers(-2 if signed else 1, 3, shape, dtype=kind)
        seed[seed == 0] = 2
        data = {k: wp.array(v, dtype=t, requires_grad=True)
                for k, v, t in (("x", x, vector), ("y", y, vector), ("s", s, dtype))}
        inputs = [words(v) for v in (x, y, s, seed)]
        outputs, gradients = [], []
        for name, fields, size in LAYOUT["operations"](width):
            args = [data[key] for key in fields]
            result = wp.zeros(LANES, dtype=dtype if size == 1 else vector, requires_grad=True)
            kernel = program(name, [v.dtype for v in args], result.dtype)
            current.clear()
            previous = sys.getprofile()
            try:
                if check:
                    sys.setprofile(capture)
                with wp.Tape() as tape:
                    wp.launch(kernel, dim=LANES, inputs=args + [placeholders] * (3 - len(args)), outputs=[result])
            finally:
                sys.setprofile(previous)
            if check:
                row = LAYOUT["registration"](base, label, name, fields)
                expected = (row["symbol"][5:], int(row["ordinal"]))
                if current != {expected}:
                    raise ValueError(f"Wrong overload {label} {name} {fields}: {current} vs {expected}")
                chosen.update(current)
            tape.zero()
            weight = seed[:, 0].copy() if width > 1 and size == 1 else seed
            tape.backward(grads={result: wp.array(weight, dtype=result.dtype)})
            outputs.append(words(result.numpy()))
            gradients.extend(words(arg.grad.numpy().copy()) for arg in args)
        if any(np.any(x) for x in gradients):
            raise ValueError(f"Unexpected integer array adjoint in {label}")
        if width == 1:
            more = controls(rng, data["x"], dtype)
            inputs.extend(more[0])
            outputs.extend(more[1])
            gradients.extend(more[2])
        blocks = [np.column_stack(cols) for cols in (inputs, outputs, gradients)]
        if tuple(cols.shape[1] for cols in blocks) != layouts[label]:
            raise ValueError(f"Incorrect sample shape for {label}")
        np.savetxt(stream, np.column_stack(blocks), fmt="%u")
    if check:
        if len(chosen) != 512:
            raise ValueError(f"Expected 512 registrations, got {len(chosen)}")
        print("Confirmed 512 integer scalar and vector registrations with separate Tape seeds")


def main():
    """Regenerate the native CPU references from the pinned Warp build."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, default=Path(__file__).with_suffix(".txt"))
    parser.add_argument("--check-overloads", action="store_true")
    args = parser.parse_args()
    if wp.__version__ != "1.20.1" or sys.byteorder != "little":
        parser.error("Use a little-endian host and warp-lang 1.20.1")
    if args.check_overloads:
        wp.config.cache_kernels = False
    with wp.ScopedDevice("cpu"), args.output.open("w", encoding="ascii") as stream:
        generate(stream, args.check_overloads)


if __name__ == "__main__":
    main()
