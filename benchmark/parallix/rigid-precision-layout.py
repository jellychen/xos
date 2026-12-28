"""Verify typed Warp rigid observations without importing a device runtime."""

import csv
from functools import cache
from hashlib import sha256
from pathlib import Path

HERE = Path(__file__).resolve().parent
WIDTH = {"s": 1, "q": 4, "v": 3, "t": 7, "m": 9, "a": 16, "p": 1}
FIXED = 37
SEED = 3544800181
OPERATIONS = (
    ("add", "qq", "q"), ("sub", "qq", "q"), ("neg", "q", "q"), ("pos", "q", "q"),
    ("mul", "qq", "q"), ("mul", "qs", "q"), ("mul", "sq", "q"), ("div", "qs", "q"),
    ("div", "sq", "q"), ("lerp", "qqs", "q"), ("dot", "qq", "s"), ("length_sq", "q", "s"),
    ("length", "q", "s"), ("normalize", "q", "q"), ("quat_inverse", "q", "q"),
    ("quat_rotate", "qv", "v"), ("quat_rotate_inv", "qv", "v"), ("quat_to_matrix", "q", "m"),
    ("isfinite", "q", "p"), ("isinf", "q", "p"), ("isnan", "q", "p"),
    ("add", "tt", "t"), ("sub", "tt", "t"), ("mul", "tt", "t"), ("mul", "ts", "t"),
    ("mul", "st", "t"), ("lerp", "tts", "t"), ("transform_multiply", "tt", "t"),
    ("transform_inverse", "t", "t"), ("transform_point", "tv", "v"), ("transform_vector", "tv", "v"),
    ("transform_get_translation", "t", "v"), ("transform_get_rotation", "t", "q"),
    ("transform_set_translation", "tv", "t"), ("transform_set_rotation", "tq", "t"),
    ("transform_point", "av", "v"), ("transform_vector", "av", "v"),
    ("div_approx", "ss", "s"), ("div_approx", "vs", "v"), ("div_approx", "sv", "v"),
    ("div_approx", "ms", "m"), ("div_approx", "sm", "m"), ("div_approx", "qs", "q"),
    ("div_approx", "sq", "q"),
    ("quat_from_matrix", "m", "q"), ("quat_from_matrix", "a", "q"),
    ("transform_from_matrix", "a", "t"), ("transform_to_matrix", "t", "a"),
    ("transform_compose", "vqv", "a"),
)


def programs():
    """Keep scalar formats distinct even when Warp shares one generic declaration."""
    for precision in (16, 32, 64):
        for name, args, result in OPERATIONS:
            # The audited catalog lists only the f32 entry of these Python functions.
            if name in ("transform_from_matrix", "transform_to_matrix", "transform_compose") and precision != 32:
                continue
            yield f"rigid{precision}.{name}.{args}", precision, name, args, result


def widths(precision, args, result):
    """Return input words including seed, result words and all input gradient words."""
    scale = 2 if precision == 64 else 1
    inputs = sum(WIDTH[i] for i in args) * scale
    if result == "p":
        return inputs, 1, 0
    output = WIDTH[result] * scale
    return inputs + output, output, inputs


def pinned(name, digest):
    """Read only a complete matching Warp reference or registration trace."""
    data = (HERE / name).read_bytes()
    if sha256(data).hexdigest() != digest:
        raise ValueError(f"Changed rigid evidence {name}")
    return data.decode("ascii").splitlines()


@cache
def manifest():
    """Keep one program per row and retain repeated generic signatures."""
    lines = pinned("rigid-precision-samples.csv", "865647a8aabf992b00e8d55c253e384553efef0b0f0b600180ce326b02dc9f17")
    rows = list(csv.DictReader(lines))
    if len({(r["symbol"], r["ordinal"]) for r in rows}) != 127:
        raise ValueError("Unexpected rigid registration count")
    for row, (label, _, name, _, _) in zip(rows, programs(), strict=True):
        if row["label"] != label or row["symbol"] != "warp." + name:
            raise ValueError(f"Invalid rigid registration for {label}")
    return rows


@cache
def reference():
    """Extract the expected result and every input gradient in lane-major order."""
    lines = iter(pinned("rigid-precision-reference.txt",
                        "3e87363ac49b908158c0082350bec196474f2ffb35423fc877fb7cb2819f37d7"))
    cases = []
    for label, precision, name, args, result in programs():
        header = f"{precision} {name} {args} {result} {FIXED} {SEED}"
        if next(lines, "") != header:
            raise ValueError(f"Unexpected rigid fixture header for {label}")
        inputs, output, gradients = widths(precision, args, result)
        words = []
        for _ in range(FIXED):
            row = next(lines, "").split()
            if len(row) != inputs + output + gradients:
                raise ValueError(f"Invalid rigid row for {label}")
            words.extend(row[inputs:])
        cases.append((label, output, gradients, ",".join(words)))
    if next(lines, None) is not None or len(cases) != 141:
        raise ValueError("Unexpected rigid fixture length")
    return cases


def verify(path, required, backends, *, lanes=FIXED, seed=SEED):
    """Verify fixed raw words or validate a stress report separately from the inventory."""
    raw = (lanes, seed) == (FIXED, SEED)
    cases = reference()
    devices = []
    index = column = count = 0
    ended = passed = False
    with path.open(encoding="utf-8") as stream:
        for line in stream:
            text = line.rstrip("\n")
            if text.startswith(("Mismatch rigid", "Rigid precision mismatch", "Traceback (most recent call last)")):
                raise ValueError("Failed rigid run")
            if text == "Rigid precision checks passed":
                if not ended or passed:
                    raise ValueError("Invalid rigid completion")
                passed = True
                continue
            if not text.startswith("PARALLIX_RIGID"):
                continue
            if ended:
                raise ValueError("Trailing rigid record")
            if text.startswith("PARALLIX_RIGID_TOTAL,"):
                if (not devices or index != len(cases) or column
                        or text != f"PARALLIX_RIGID_TOTAL,{len(devices)},{count},0"):
                    raise ValueError("Invalid rigid totals")
                ended = True
                continue
            fields = text.split(",", 10)
            if (len(fields) != 10 + raw or fields[0] != "PARALLIX_RIGID" or not fields[2].isdecimal()
                    or fields[1] not in backends or index >= len(cases)):
                raise ValueError("Invalid rigid record")
            device = (fields[1], int(fields[2]))
            if device[0] in {"CPU", "CPU JIT", "cpp-jit-llvm"} and device[1]:
                raise ValueError("Unexpected rigid host adapter")
            if index == 0 and fields[3] != cases[0][0]:
                if not devices:
                    raise ValueError("Missing first rigid program")
                index, column = 1, 0
            if index == 0:
                if device in devices or (not devices and device != ("CPU", 0)):
                    raise ValueError("Duplicate or unexpected rigid device")
                devices.append(device)
            elif device != devices[column]:
                raise ValueError("Rigid device order changed")
            label, values, gradients, expected = cases[index]
            if fields[3:10] != [label, str(lanes), str(seed), str(values), str(gradients), "0", "0"]:
                raise ValueError(f"Incorrect rigid summary for {label}")
            if raw and fields[10] != expected:
                raise ValueError(f"Warp rigid mismatch at {label}")
            count += (values + gradients) * lanes
            column += 1
            if index and column == len(devices):
                index += 1
                column = 0
    if not passed or not set(required) <= set(devices):
        raise ValueError("Incomplete rigid evidence")
    return tuple(devices)


def attach(signatures, evidence, bits):
    """Attach all output and input columns only after raw evidence has passed."""
    for row, (label, values, gradients, _) in zip(manifest(), reference(), strict=True):
        key = ("kernel", row["symbol"], int(row["ordinal"]))
        if signatures.get(key) != (row["signature"], row["inputs"]):
            raise ValueError(f"Changed rigid signature {key}")
        record = evidence.setdefault(key, ["unverified", "unverified", "unverified", bits, "unverified"])
        for index, start, size in ((0, 0, values), (2, values, gradients)):
            if not size:
                continue
            columns = " ".join(map(str, range(start, start + size)))
            sample = f"sampled {label} {columns} ({FIXED} lanes)"
            record[index] = sample if record[index] == "unverified" else record[index] + " | " + sample

