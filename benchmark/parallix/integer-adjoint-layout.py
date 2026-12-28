"""Define integer Tape input, forward and gradient columns in device word order."""

TYPES = ("int8", "uint8", "int16", "uint16", "int32", "uint32", "int64", "uint64")
SCALAR = (("add", "xy"), ("sub", "xy"), ("mul", "xy"), ("div", "xy"), ("mod", "xy"),
          ("pos", "x"), ("neg", "x"), ("abs", "x"), ("min", "xy"), ("max", "xy"),
          ("clamp", "xys"), ("where", "xys"))
VECTOR = (("add", "xy"), ("sub", "xy"), ("neg", "x"), ("pos", "x"), ("abs", "x"),
          ("min", "xy"), ("max", "xy"), ("cw_mul", "xy"), ("cw_div", "xy"),
          ("mul", "xs"), ("mul", "sx"), ("div", "xs"), ("div", "sy"))
REDUCED = (("dot", "xy"), ("length_sq", "x"), ("min", "x"), ("max", "x"))


def operations(width):
    """Describe one independently seeded operation per target registration."""
    if width == 1:
        yield from ((name, args, 1) for name, args in SCALAR)
    else:
        yield from ((name, args, width) for name, args in VECTOR)
        if width == 3:
            yield "cross", "xy", width
        yield from ((name, args, 1) for name, args in REDUCED)


def blocks():
    """Return each type, width and block name in order of execution."""
    for dtype in TYPES:
        for width in range(1, 5):
            yield dtype, width, f"intgrad.{dtype}.{width}"


def shapes():
    """Append a mixed floating branch and integer conversion controls to scalar blocks."""
    for dtype, width, label in blocks():
        words = 1 + int(dtype.endswith("64"))
        stride = (3 * width + 1) * words
        forward = sum(size * words for _, _, size in operations(width))
        gradients = sum(words * (1 if slot == "s" else width)
                        for _, args, _ in operations(width) for slot in args)
        if width == 1:
            stride += 3
            forward += 3
            gradients += words + 4
        yield label, (stride, forward, gradients)


def columns():
    """Locate the result and each argument's separate partial for every registration."""
    layout = dict(shapes())
    for dtype, width, label in blocks():
        words = 1 + int(dtype.endswith("64"))
        forward, gradient = 0, layout[label][1]
        for name, args, size in operations(width):
            count = words * sum(1 if slot == "s" else width for slot in args)
            yield (label, name, args, range(forward, forward + size * words),
                   range(gradient, gradient + count))
            forward += size * words
            gradient += count


def registration(base, label, name, fields):
    """Choose the existing forward row in operand order, then trace it in the Warp driver."""
    _, dtype, width = label.split(".")
    origin = f"integer.{dtype}" if width == "1" else f"vec{width}.{dtype}"
    # The uint32 condition was originally covered by a floating branch.
    if dtype == "uint32" and name == "where":
        origin = "linear.vec3"
    rows = [row for row in base if row["label"] == origin and row["symbol"] == "warp." + name
            and (name != "where" or row["inputs"].startswith(f"cond={dtype},"))]
    # Use positions in the existing forward fixture to disambiguate
    # vector/scalar argument order and the one-argument extrema.
    rows.sort(key=lambda row: int(row["columns"].split()[0]))
    pair = width != "1" and name in ("mul", "div", "min", "max")
    if len(rows) != 1 + int(pair):
        raise ValueError(f"Missing or ambiguous forward registration for {label} {name}")
    return rows[int(fields in ("sx", "sy") or (name in ("min", "max") and fields == "x"))]
