"""Validate Warp generic calls and raw device results separately from concrete scalar math."""

from functools import cache
from hashlib import sha256
from pathlib import Path
import runpy

HERE = Path(__file__).resolve().parent
VERIFY = runpy.run_path(str(HERE / "program-trace.py"))["verify_programs"]
BITS = ("bit_and", "bit_or", "bit_xor", "invert", "lshift", "rshift")
ROUND = ([(name, 4) for name in ("ceil", "floor", "frac", "rint", "round", "trunc")] +
         [(name, 12) for name in ("nonzero", "sign", "step", "floordiv")])
CLASSIFY = ("isfinite", "isinf", "isnan")
LANES, SEED = 131, 91570326
EXTRA = ("int8", "uint8", "int16", "uint16", "int64", "uint64")
STRIDES = (4, 20, 24, 4, 20, 24, 24, 24, 24, 24, 48, 48, 2, 6)


def selections(index):
    """Keep each signed and unsigned probe independent even where the ordinal is shared."""
    if index < 6:
        shape = index % 3
        extra = [[("bit_count", 8)], [("mod", 49)], []][shape]
        return [(op, (8, 33, 34)[shape]) for op in BITS] + extra
    if index < 12:
        return [(op, 34) for op in BITS]
    if index == 12:
        return ROUND
    return [(op, i) for i in (4, 17, 21, 34) for op in CLASSIFY] + [("unot", 0)]


STRESS = (4097, 275631124)
DIGESTS = {
    LANES: "09fb566d4fe8a8341f73334430ef4091d80271e78a3bdf595f7d36d27d3ea569",
    STRESS[0]: "cbb1b6c3d6fab6f58ae517dd4ea7c91cb8ab9ab3c79e4a4a9c8b9673f99aa3ed",
}


@cache
def reference():
    """Load the fixed transcript once for repeated cross-device verification."""
    return decode(HERE / "generic-reference.txt", LANES)


def decode(path, lanes):
    """Verify all inputs and CPU words. Retain each output including signed zero."""
    data = path.read_bytes().replace(b"\r\n", b"\n")
    if sha256(data).hexdigest() != DIGESTS[lanes]:
        raise ValueError("Changed generic reference")
    source = iter(data.decode("ascii").splitlines())
    cases = []
    for index, stride in enumerate(STRIDES):
        count = len(selections(index)) * (stride // 4 if index < 12 else 1)
        fields = [str(index), str(lanes)]
        for _ in range(lanes):
            row = next(source, "").split()
            if len(row) != stride + count:
                raise ValueError("Incomplete generic reference")
            fields.extend(row[stride:])
        cases.append(",".join(fields))
    if next(source, None) is not None:
        raise ValueError("Trailing generic rows")
    return cases


def verify(path, required, backends, *, cases=None):
    """Reject missing devices, missing programs, altered words or repeated completion."""
    return VERIFY(path, required, backends, "generic", "PARALLIX_GENERIC",
                  "Generic checks passed", reference() if cases is None else cases)


def descriptor(name, ordinal):
    """Derive the registered argument names, parameter bounds and dispatch mechanism."""
    params = "a"
    bound = "warp._src.types."
    explicit = False
    if name in BITS or name in ("bit_count", "mod"):
        params = "x" if name == "bit_count" else ("a" if name == "invert" else "a b")
        dtype = bound + ("Scalar" if name == "mod" else "Int")
        explicit = ordinal == 8
        if ordinal in (33, 49):
            dtype = f"vector(length=0, dtype={dtype})"
        elif ordinal == 34:
            dtype = f"matrix(shape=(0, 0), dtype={dtype})"
    elif name in CLASSIFY:
        dtype = bound + "Float"
        explicit = ordinal in (4, 21)
        dtype = {4: dtype, 17: f"vector(length=0, dtype={dtype})", 21: f"quat(dtype={dtype})",
                 34: f"matrix(shape=(0, 0), dtype={dtype})"}[ordinal]
    elif name == "unot":
        dtype = bound + "bool"
    else:
        params = "a b" if name == "floordiv" else "x"
        dtype = bound + ("Float" if ordinal == 4 else "Scalar")
        explicit = True
    signature = f"({', '.join(params.split())})"
    return (signature, ", ".join(f"{p}={dtype}" for p in params.split())), explicit


def attach(signatures, evidence, bits):
    """Link full typed device traces to registrations, keeping explicit calls visible."""
    added = set()
    for index, stride in enumerate(STRIDES):
        width = stride // 4 if index < 12 else 1
        kind = ("int32" if index < 3 else "uint32" if index < 6 else
                EXTRA[index - 6] if index < 12 else "float32")
        for slot, (name, ordinal) in enumerate(selections(index)):
            key = ("kernel", "warp." + name, ordinal)
            signature, explicit = descriptor(name, ordinal)
            if signatures.get(key) != signature or (key in evidence and key not in added):
                raise ValueError(f"Changed or duplicate generic call {key}")
            how = "explicit" if explicit else "ordinary"
            columns = " ".join(str(slot * width + j) for j in range(width))
            dtype = "bool" if name == "unot" else kind
            label = f"sampled generic.{how}.{index} {columns} ({LANES} rows, {dtype})"
            if key in added:
                evidence[key][0] += " | " + label
            else:
                evidence[key] = [label, "unverified", "unverified", bits, "unverified"]
                added.add(key)
    if len(added) != 43:
        raise ValueError("Incomplete generic registration map")

