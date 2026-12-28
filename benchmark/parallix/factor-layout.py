"""Audit small matrix factorization and seeded Warp gradients."""

from functools import cache
from hashlib import sha256
from pathlib import Path
import runpy

HERE = Path(__file__).resolve().parent
VERIFY = runpy.run_path(str(HERE / "program-trace.py"))["verify_programs"]


def cases():
    """Yield the overload, precision, side length and number of returned coefficients."""
    for name, n, count in (("svd2", 2, 10), ("qr3", 3, 18), ("eig3", 3, 12), ("svd3", 3, 21)):
        for ordinal, bits in enumerate((16, 32, 64, 32, 32)):
            yield name, ordinal, bits, n, count

FIXED = "9dffd9f5c44f195f3e011b594e2759d3b8f119721ebefd5342ed78c75720712a"
STRESS = "ba140b9f0c543f7640781bad07e219717881420d646bbc9a22005f19b39c6d87"


@cache
def reference(stress=False):
    """Derive the exact fixed trace or pressure counters from the pinned program list."""
    data = (HERE / "factor-reference.txt").read_bytes()
    if sha256(data).hexdigest() != FIXED:
        raise ValueError("Changed factorization reference")
    lines = iter(data.decode("ascii").splitlines())
    if next(lines) != "73 2801951153":
        raise ValueError("Changed factor seed")
    lanes, seed = (4097, 1910604301) if stress else (73, 2801951153)
    records = []
    for name, ordinal, bits, n, count in cases():
        if next(lines, "") != f"{name} {ordinal} {bits} {n} {count}":
            raise ValueError("Changed factor signature")
        stride = (n*n + count) * (2 if bits == 64 else 1)
        fields = [name, str(ordinal), str(lanes), str(seed), str(lanes * stride), "0", "0"]
        for _ in range(73):
            row = next(lines, "").split()
            if len(row) != 2 * stride:
                raise ValueError("Incomplete factor input")
            if not stress:
                fields.extend(row[stride:])
        records.append(",".join(fields))
    if next(lines, None) is not None:
        raise ValueError("Extra factor inputs")
    return tuple(records)


def verify(path, required, backends, stress=False):
    """Check complete rosters, all fixed words and pressure summaries for each signature."""
    return VERIFY(path, required, backends, "factor", "PARALLIX_FACTOR",
                  "Factor checks passed", reference(stress), key_fields=2)


def signature(name, ordinal, bits, n):
    """Identify the registered return-value and output-parameter forms separately."""
    if ordinal < 3:
        return "(A)", f"A=mat{n}{n}" + {16: "h", 32: "f", 64: "d"}[bits]
    matrix = f"matrix(shape=({n}, {n}), dtype=warp._src.types.Float)"
    vector = f"vector(length={n}, dtype=warp._src.types.Float)"
    if ordinal == 3:
        return "(A)", f"A={matrix}"
    if name == "qr3":
        return "(A, Q, R)", f"A={matrix}, Q={matrix}, R={matrix}"
    if name == "eig3":
        return "(A, Q, d)", f"A={matrix}, Q={matrix}, d={vector}"
    return "(A, U, sigma, V)", f"A={matrix}, U={matrix}, sigma={vector}, V={matrix}"


def attach(signatures, evidence, devices):
    """Credit exact registered signatures only after comparing every tested factor and adjoint."""
    adapters = ", ".join(f"{name}[{index}]" for name, index in devices)
    for name, ordinal, bits, n, count in cases():
        key = "kernel", "warp." + name, ordinal
        if signatures.get(key) != signature(name, ordinal, bits, n):
            raise ValueError(f"Changed matrix factor registration {key}")
        entry = evidence.setdefault(key, ["unverified"] * 5)
        words = 2 if bits == 64 else 1
        columns = {0: range(count * words), 2: range(count * words, (count + n*n) * words)}
        observed = {i: " ".join(map(str, values)) for i, values in columns.items()}
        if len(devices) > 1:
            observed[3] = adapters
        note = ", explicit Warp overload" if ordinal == 3 else ", output parameters" if ordinal == 4 else ""
        for position, values in observed.items():
            record = (f"sampled factor.{name} {values} "
                      f"({name}#{ordinal}, float{bits}, 73 lanes, independent Tape seeds{note})")
            entry[position] = record if entry[position] == "unverified" else entry[position] + " | " + record
