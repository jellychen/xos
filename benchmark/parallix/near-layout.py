"""Audit Warp CPU expect_near signatures, including every literal diagnostic byte."""

from functools import cache
from hashlib import sha256
from pathlib import Path
import runpy
import struct

HERE = Path(__file__).resolve().parent
VERIFY = runpy.run_path(str(HERE / "program-trace.py"))["verify_programs"]
SEED = 3805137559
LANES = 19
EXPLICIT = (4, 21)


def shapes():
    """Ordinal order is part of the Warp 1.20.1 registration contract."""
    for dtype in ("bfloat16", "float16", "float32", "float64", "float32"):
        yield "scalar", dtype, 1, 0
    for dtype in ("float16", "float32", "float64"):
        for n in (2, 3, 4, 6):
            yield "vector", dtype, n, 0
    yield "vector", "float32", 5, 0
    for dtype in ("float16", "float32", "float64", "float32"):
        yield "quat", dtype, 4, 0
    for dtype in ("float16", "float32", "float64"):
        for n in (2, 3, 4, 6):
            yield "matrix", dtype, n, n
    yield "matrix", "float32", 2, 3


STRESS = (65, 3230995637)
DIGESTS = {(LANES, SEED): "1c32cfd1b690f0463dd0d02b9920bcd6a7638a3bbdb6425deaf6396fbfa2596e",
           STRESS: "da0fc5c90bdf50a0f3da603c366d479b16e51f25672cb6f3440a9c316fdb1d92"}


def decode(data, lanes, seed):
    """Bind the original words and transcript to one exact set of compiler selections."""
    if sha256(data).hexdigest() != DIGESTS[lanes, seed] or struct.unpack_from("<III", data) != (0x4e523031, lanes, seed):
        raise ValueError("Changed Warp near fixture")
    offset = 12
    cases = []
    for ordinal, (_, dtype, rows, cols) in enumerate(shapes()):
        width = 2 if dtype == "float64" else 1
        offset += 4 * lanes * width * (2 * rows * max(1, cols) + 1)
        size, = struct.unpack_from("<I", data, offset)
        offset += 4
        block = data[offset:offset + size]
        offset += size
        if (not block.startswith(f"ordinal {ordinal}\ncase 0\ncase 1\nError,".encode())
                or block.count(b"case ") != lanes or len(block) != size):
            raise ValueError(f"Invalid near transcript {ordinal}")
        cases.append(f"{ordinal},{lanes},{seed},{size},{block.hex()}")
    if offset != len(data) or len(cases) != 35:
        raise ValueError("Incomplete near fixture")
    return cases


@cache
def reference():
    """Read exact input encodings and native diagnostic bytes without importing Warp."""
    data = bytes.fromhex((HERE / "near-reference.txt").read_text(encoding="ascii"))
    return decode(data, LANES, SEED)


def verify(path, required, backends, *, cases=None):
    """Require every diagnostic byte in program and adapter order."""
    return VERIFY(path, required, backends, "near", "PARALLIX_NEAR", "Near checks passed",
                  reference() if cases is None else cases)


def signature(ordinal, kind, dtype, rows, cols):
    """Retain unspecialized input spellings and mark explicitly selected calls separately."""
    generic = ordinal in (4, 17, 21, 34)
    real = "warp._src.types.Float" if generic else dtype
    code = {"float16": "h", "float32": "f", "float64": "d"}.get(dtype)
    if kind == "scalar":
        item = real
    elif kind == "vector":
        item = (f"vector(length={0 if generic else rows}, dtype={real})" if generic or rows == 6
                else f"vec{rows}{code}")
    elif kind == "quat":
        item = f"quat(dtype={real})" if generic else f"quat{code}"
    else:
        axes = (0, 0) if generic else (rows, cols)
        item = f"matrix(shape={axes}, dtype={real})" if generic or rows == 6 else f"mat{rows}{cols}{code}"
    return "(a, b, tolerance=1e-06)", f"a={item}, b={item}, tolerance={real}"


def attach(signatures, evidence, bits):
    """Only link transcript samples after matching the complete registration."""
    for ordinal, shape in enumerate(shapes()):
        key = ("kernel", "warp.expect_near", ordinal)
        if signatures.get(key) != signature(ordinal, *shape):
            raise ValueError(f"Changed near registration {key}")
        method = "explicit Warp overload" if ordinal in EXPLICIT else "default Warp resolution"
        item = evidence.setdefault(key, ["unverified"] * 5)
        if item[0] != "unverified" and not item[0].startswith("sampled diagnostic.bytes "):
            raise ValueError("Unexpected diagnostic evidence")
        case = f"sampled near.{ordinal} ({method}, {LANES} comparisons, full stdout)"
        item[0] = case if item[0] == "unverified" else item[0] + " | " + case
        item[1] = f"sampled near.{ordinal} (exact tolerance, signed zero, negative limit, infinity, NaN)"
        item[3] = bits

