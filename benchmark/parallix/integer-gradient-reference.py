"""Probe Warp's integer Tape behavior independently of the Parallix CPU sample counts."""

import argparse
import csv
from pathlib import Path
import sys

import numpy as np
import warp as wp
from warp._src.codegen import Adjoint
from warp._src.context import builtin_functions


TYPES = ("int8", "uint8", "int16", "uint16", "int32", "uint32", "int64", "uint64")
NAMES = ("add", "div", "mod", "mul", "neg", "pos", "sub", "abs", "clamp", "max", "min")


def program(dtype):
    """Keep the eleven primal outputs separate so seeds can isolate one operation."""
    @wp.kernel
    def run(a: wp.array[dtype], b: wp.array[dtype], c: wp.array[dtype], result: wp.array2d[dtype]):
        i = wp.tid()
        x = a[i]
        y = b[i]
        z = c[i]
        result[i, 0] = x + y
        result[i, 1] = x / y
        result[i, 2] = x % y
        result[i, 3] = x * y
        result[i, 4] = -x
        result[i, 5] = +x
        result[i, 6] = x - y
        result[i, 7] = wp.abs(x)
        result[i, 8] = wp.clamp(x, y, z)
        result[i, 9] = wp.max(x, y)
        result[i, 10] = wp.min(x, y)

    return run


def probe(name):
    """Run a nonuniform seed on each result and capture all three input gradients."""
    dtype = getattr(wp, name)
    x = [0, 1, 2, 3, 4, 5, 7, 8] if name.startswith("u") else [-5, -1, 0, 1, 2, 3, 7, 8]
    data = [x, [1, 2] * 4, [5] * 8]
    inputs = [wp.array(np.array(values, dtype=name), requires_grad=True) for values in data]
    output = wp.zeros((8, len(NAMES)), dtype=dtype, requires_grad=True)
    tape = wp.Tape()
    with tape:
        wp.launch(program(dtype), dim=8, inputs=inputs, outputs=[output])
    for column, operation in enumerate(NAMES):
        tape.zero()
        seeds = np.zeros((8, len(NAMES)), dtype=name)
        seeds[:, column] = [1, 2] * 4
        tape.backward(grads={output: wp.array(seeds)})
        gradients = [value.grad.numpy().copy() for value in inputs]
        count = sum(np.count_nonzero(value) for value in gradients)
        if name == "float32" and operation == "mul":
            expected = [seeds[:, column] * data[1], seeds[:, column] * data[0], np.zeros(8)]
            if not all(np.array_equal(a, b) for a, b in zip(gradients, expected)):
                raise ValueError("Incorrect float32 control gradients")
        yield [name, operation, count, *(value.tolist() for value in gradients)]


def generate():
    """Require actual integer overload choices to match the pinned forward registrations."""
    with Path(__file__).with_name("warp-samples.csv").open(encoding="utf-8") as source:
        expected = {(row["symbol"], int(row["ordinal"])) for row in csv.DictReader(source)
                    if row["label"].startswith("integer.") and row["symbol"][5:] in NAMES}
    chosen = set()

    def capture(frame, event, fn):
        if (event == "return" and frame.f_code is Adjoint.resolve_func.__code__
                and fn is not None and fn.key in NAMES):
            chosen.add(("warp." + fn.key, builtin_functions[fn.key].overloads.index(fn)))

    previous = sys.getprofile()
    cache = wp.config.cache_kernels
    try:
        wp.config.cache_kernels = False
        sys.setprofile(capture)
        rows = [row for name in TYPES for row in probe(name)]
    finally:
        sys.setprofile(previous)
        wp.config.cache_kernels = cache
    if len(expected) != 88 or chosen != expected:
        raise ValueError(f"Unexpected Warp integer overloads {chosen ^ expected}")
    control = list(probe("float32"))
    if any(row[2] for row in rows):
        raise ValueError("Nonzero integer gradients on a pinned Warp CPU case")
    return rows + control


def main():
    """Write oracle observations without granting Parallix numerical coverage."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    if wp.__version__ != "1.20.1":
        parser.error("Use warp-lang 1.20.1")
    with wp.ScopedDevice("cpu"):
        rows = generate()
    with args.output.open("w", encoding="utf-8", newline="") as stream:
        writer = csv.writer(stream)
        writer.writerow(["dtype", "op", "nonzero", "da", "db", "dc"])
        writer.writerows(rows)
    print("Confirmed 88 Warp integer registrations with zero gradients on these inputs only")


if __name__ == "__main__":
    main()
