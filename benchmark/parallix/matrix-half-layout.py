"""Share the packed binary16 matrix fixture layout with the independent log auditor."""

# m, v and s denote matrix, vector and scalar. A predicate has no derivative.
OPERATIONS = (
    ("add", "mm", "m"), ("sub", "mm", "m"), ("neg", "m", "m"), ("pos", "m", "m"),
    ("cw_mul", "mm", "m"), ("cw_div", "mm", "m"), ("ddot", "mm", "s"),
    ("trace", "m", "s"), ("transpose", "m", "m"), ("get_diag", "m", "v"),
    ("mul", "sm", "m"), ("mul", "ms", "m"), ("div", "ms", "m"), ("div", "sm", "m"),
    ("mul", "mv", "v"), ("mul", "vm", "v"), ("mul", "mm", "m"), ("lerp", "mms", "m"),
    ("isfinite", "m", "p"), ("isinf", "m", "p"), ("isnan", "m", "p"),
    ("determinant", "m", "s"), ("inverse", "m", "m"),
)


def programs():
    """Enumerate the three small square orders and the spatial 6x6 order."""
    for n in (2, 3, 4, 6):
        for name, arguments, result in OPERATIONS:
            if n != 6 or name not in ("inverse", "determinant"):
                yield f"halfmat.{n}.{name}.{arguments}", n, name, arguments, result


def shapes():
    """Count operand, seed, forward and input-adjoint components per test."""
    for label, n, _, arguments, result in programs():
        size = {"m": n * n, "v": n, "s": 1, "p": 1}
        inputs = sum(size[a] for a in arguments)
        outputs = size[result]
        yield label, (inputs, outputs, 0) if result == "p" else (inputs + outputs, outputs, inputs)
