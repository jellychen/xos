"""Describe packed AtomicGrad fixtures and validate optional per-device evidence."""

import csv
from hashlib import sha256
from pathlib import Path


HERE = Path(__file__).resolve().parent
INDICES = ("int16", "int32", "int64", "int8", "uint16", "uint32", "uint64", "uint8",
           "rank2", "rank3", "rank4")
OPS = ("atomic_add", "atomic_sub", "atomic_min", "atomic_max")
LANES = 37
UNIQUE = 16


def groups():
    """Emit one group for each concrete index type and supported storage rank."""
    for group, key in enumerate(INDICES):
        rank = 1 if group < 8 else group - 6
        for operation in OPS:
            yield key, rank, operation, LANES << (rank - 1)


def registrations():
    """Pin only direct arrays, excluding indexed, private and segmented alternatives."""
    with (HERE / "warp-samples.csv").open(encoding="utf-8") as source:
        direct = {(r["label"].split(".")[1], r["symbol"][5:]): int(r["ordinal"])
                  for r in csv.DictReader(source) if r["label"].startswith("atomic.")
                  and r["inputs"].startswith("arr=array(") and r["symbol"][5:] in OPS}
    required = {(key, operation) for key, _, operation, _ in groups()}
    if direct.keys() != required or len({(op, n) for (_, op), n in direct.items()}) != len(required):
        raise ValueError("Missing or duplicate direct atomic registrations")
    return direct


def reference():
    """Return final storage, uncontended old words and operand gradients in device order."""
    data = (HERE / "atomic-adjoint-reference.txt").read_bytes()
    if sha256(data).hexdigest() != "f0a9ef1b5b5a4bc27ef2f4d0da0d7814ba57cea6dce0f58a8b0a3d451debaa0a":
        raise ValueError("Atomic adjoint Warp reference bytes differ")
    result = []
    for (key, rank, op, size), line in zip(groups(), data.splitlines(), strict=True):
        row = list(map(int, line.split()))
        offset = LANES * (rank + 2) + size
        if len(row) != offset + UNIQUE + size + LANES or any(w < 0 or w >= 2**32 for w in row):
            raise ValueError(f"Malformed atomic adjoint fixture {key} {op}")
        result.append((key, str(OPS.index(op)), row[offset:]))
    return result


def verify(path, devices, backends):
    """Require every matching adapter and a complete, ordered CPU-first comparison."""
    expected = reference()
    seen = set()
    index = 0
    complete = False
    for line in path.read_text(encoding="utf-8").splitlines():
        if line.startswith("PARALLIX_ATOMIC_ADJOINT,"):
            _, name, ordinal, key, operation, *raw = line.split(",")
            device = (name, int(ordinal))
            if complete or name not in backends or device[1] < 0:
                raise ValueError(f"Unexpected atomic adjoint device in {path}")
            if index == 0:
                if not seen and device != ("CPU", 0):
                    raise ValueError(f"Expected CPU first in {path}")
                if device in seen:
                    raise ValueError(f"Duplicate atomic adjoint device in {path}")
                seen.add(device)
                current = device
            label, op, words = expected[index]
            if device != current or key != label or operation != op:
                raise ValueError(f"Out-of-order atomic adjoint {device} {key} {operation}")
            if list(map(int, raw)) != words:
                raise ValueError(f"Atomic adjoint Warp mismatch {device} {key} {operation}")
            index = (index + 1) % len(expected)
        elif line == "Atomic adjoint checks passed":
            if complete or index or not seen:
                raise ValueError(f"Incomplete or repeated atomic adjoint run in {path}")
            complete = True
        elif "Atomic gradient mismatch" in line or line.startswith("Traceback (most recent call last)"):
            raise ValueError(f"Failed atomic adjoint run in {path}")
    if not complete or not set(devices) <= seen:
        raise ValueError(f"Missing atomic adjoint results in {path}")
    return seen
