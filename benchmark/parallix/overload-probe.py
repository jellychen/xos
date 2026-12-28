"""Check the Warp overload selected by candidate calls for each unsampled registration."""

import argparse
from collections import Counter
import csv
from pathlib import Path

import warp as wp
from warp._src import context, types
from warp._src.codegen import Adjoint, WarpCodegenError


def specialize(value):
    """Substitute one concrete type for an ordinary generic numeric parameter."""
    if value is types.Int:
        return wp.int32
    if value is types.Float or value is types.Scalar:
        return wp.float32
    if not types.type_is_generic(value):
        return value
    kind = getattr(value, "_wp_generic_type_str_", None)
    if kind not in ("vec_t", "mat_t", "quat_t", "transform_t"):
        return None
    scalar = specialize(types.type_scalar_type(value))
    if scalar is None:
        return None
    if kind == "quat_t":
        return wp.types.quaternion(dtype=scalar)
    if kind == "transform_t":
        return wp.types.transformation(dtype=scalar)
    # Width five avoids the predeclared two-, three-, four- and six-component aliases.
    shape = tuple(n or 5 for n in value._shape_)
    if kind == "vec_t":
        return wp.types.vector(length=shape[0], dtype=scalar)
    return wp.types.matrix(shape=shape, dtype=scalar)


def arguments(name, overload):
    """Use real array descriptors and preserve the coordinate count and type."""
    parameters = overload.input_types
    if name.startswith("atomic_"):
        rank = sum(k in parameters for k in "ijkl")
        array_type = type(parameters["arr"])
        if array_type is types.fixedarray:
            array = array_type(dtype=wp.uint32, shape=(2,) * rank)
        else:
            array = array_type(dtype=wp.uint32, ndim=rank)
        return tuple(array if key == "arr" else specialize(value) if key in "ijkl" else wp.uint32
                     for key, value in parameters.items())
    if name == "lower_bound":
        dtype = specialize(parameters["value"])
        return tuple(wp.array(dtype=dtype) if k == "arr" else specialize(v) for k, v in parameters.items())
    if overload.variadic:
        return None
    result = tuple(specialize(t) for t in parameters.values())
    if any(t is None or types.type_is_generic(t) or types.type_repr(t).startswith("tile(") for t in result):
        return None
    return result


def inspect(row):
    """Collect type-level evidence only. No kernel is generated, executed or credited here."""
    name = row["symbol"].removeprefix("warp.")
    entry = context.builtin_functions[name]
    number = int(row["ordinal"])
    overloads = getattr(entry, "overloads", [entry])
    overload = overloads[number]
    description = ", ".join(f"{k}={types.type_repr(v)}" for k, v in overload.input_types.items())
    if description != row["inputs"]:
        raise ValueError(f"Changed Warp signature {name}[{number}]")
    if not entry.is_builtin():
        return ("needs_case", "", "")
    args = arguments(name, overload)
    if args is None:
        return ("needs_case", "", "")
    provided = ", ".join(types.type_repr(t) for t in args)
    try:
        selected = Adjoint.resolve_func(None, entry, args, {}, None)
    except WarpCodegenError:
        return ("no_match", "", provided)
    ordinal = overloads.index(selected)
    return ("same" if number == ordinal else "other", str(ordinal), provided)


def collect(inventory):
    """Keep separate provenance for each unsampled kernel overload in a complete inventory."""
    if wp.__version__ != "1.20.1":
        raise ValueError("Expected warp-lang 1.20.1")
    with inventory.open(encoding="utf-8") as source:
        rows = [r for r in csv.DictReader(source) if r["scope"] == "kernel" and r["symbol"] != "warp.select"]
    if len(rows) != 2924 or len({(r["symbol"], int(r["ordinal"])) for r in rows}) != 2924:
        raise ValueError("Incomplete or duplicated kernel inventory")
    pending = []
    for row in rows:
        if row["forward"] == "unverified":
            pending.append([row[k] for k in ("symbol", "ordinal", "signature", "inputs", "hidden")] + list(inspect(row)))
        elif not row["forward"].startswith("sampled "):
            raise ValueError("Unexpected sample status")
    return pending


def main():
    """Report dispatch choices without changing numerical or device coverage."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("inventory", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    if args.inventory.resolve() == args.output.resolve():
        parser.error("Provide an output separate from the input inventory")
    pending = collect(args.inventory)
    with args.output.open("w", encoding="utf-8", newline="") as stream:
        writer = csv.writer(stream, lineterminator="\n")
        writer.writerow(("symbol", "ordinal", "signature", "inputs", "hidden",
                         "resolution", "selected_ordinal", "candidate_inputs"))
        writer.writerows(pending)
    print(f"{len(pending)} unverified, candidate overload resolution {dict(Counter(r[5] for r in pending))}")
    print("Type selection only. No additional numerical evidence.")


if __name__ == "__main__":
    main()

