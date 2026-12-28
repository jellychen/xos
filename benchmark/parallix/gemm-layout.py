"""Verify rectangular tile products and reverse sweeps from Warp CPU."""

import csv
from functools import cache
from hashlib import sha256
import io
from pathlib import Path
import runpy

HERE = Path(__file__).resolve().parent
VERIFY = runpy.run_path(str(HERE / "program-trace.py"))["verify_programs"]
REJECTED = tuple(f"{mode}{bits}" for bits in (16, 32, 64) for mode in ("update", "return"))
KINDS = ("scalar", "outer", "wide", "tall", "inner", "scaled", "full", "transposed",
         "add", "subtract", "blend", "zero", "negative-zero", "zero-product", "view", "empty")
ORDINALS = (2, 3) * 3 + (1,) * 8 + (0,) * 8
OUTPUTS = (4,) * len(KINDS)
LANES, SEED = 512, 791621
BATCHES = {"stress": (65536, 4023981211, "4b62a6a6f0732532e7def5e6337d26da6f0fdb49fef47be36c1a723d90a5fc4f")}


@cache
def manifest():
    """Require all recorded real products and error-only overloads, retaining the input variants per registration."""
    data = (HERE / "gemm-samples.csv").read_bytes()
    if sha256(data).hexdigest() != "8070d233292fb7f2d92e0bcb391d334f8a54cc37ee99663070daea15dde19e31":
        raise ValueError("Changed gemm trace")
    rows = list(csv.DictReader(io.StringIO(data.decode("ascii"))))
    if tuple(r["program"] for r in rows) != REJECTED + KINDS:
        raise ValueError("Incomplete gemm manifest")
    targets = {}
    for i, row in enumerate(rows):
        key = ("kernel", row["symbol"], int(row["ordinal"]))
        if key != ("kernel", "warp.tile_matmul", ORDINALS[i]):
            raise ValueError(f"Changed gemm overload {key}")
        if bool(row["error"]) != (i < len(REJECTED)):
            raise ValueError("Changed complex error classification")
        targets.setdefault(key, []).append(row)
    return targets


@cache
def reference():
    """Pin the complete raw result table, including signed zeros."""
    data = (HERE / "gemm-reference.txt").read_bytes()
    if sha256(data).hexdigest() != "094acc9da2eb662935f5abfc88df39811582865a9036ac5b2e1c8df0113cfd69":
        raise ValueError("Changed gemm reference")
    lines = data.decode("ascii").splitlines()
    if len(lines) != 1 + 3 * len(KINDS) or lines[0] != f"{LANES} {SEED}":
        raise ValueError("Invalid gemm header")
    records = []
    for i, name in enumerate(KINDS):
        key, inputs, result = lines[1 + 3*i:4 + 3*i]
        values = result.split()
        if (key != name or len(inputs.split()) != 4 * LANES
                or len(values) != OUTPUTS[i] * LANES or any(not 0 <= int(v) < 2**32 for v in values)):
            raise ValueError(f"Invalid gemm reference {name}")
        records.append(f"{name},{LANES},{SEED},{len(values)},0," + ",".join(values))
    return records


def errors():
    """Reassemble the six exact, precision-specific Warp error reports in source order."""
    rows = {r["program"]: r["error"] for group in manifest().values() for r in group if r["error"]}
    return [f"PARALLIX_COMPLEX_REJECTION,{name},{rows[name]}" for name in REJECTED]


def verify(path, required, backends, *, batch="fixed"):
    """Require all input lanes, outputs and devices in reference order."""
    if batch == "fixed":
        lanes, seed = LANES, SEED
        expected = reference()
    else:
        lanes, seed, _ = BATCHES[batch]
        expected = [f"{name},{lanes},{seed},{OUTPUTS[i] * lanes},0" for i, name in enumerate(KINDS)]
    devices = VERIFY(path, required, backends, "gemm", "PARALLIX_GEMM",
                     "Gemm checks passed", expected)
    with path.open(encoding="utf-8") as stream:
        observed = [line.rstrip("\n") for line in stream if line.startswith("PARALLIX_COMPLEX_REJECTION")]
    if observed != errors():
        raise ValueError("Missing or changed complex rejection")
    return devices


def attach(signatures, evidence, devices):
    """Keep type errors separate from real-valued forward and backward records."""
    for key, rows in manifest().items():
        if any(signatures.get(key) != (r["signature"], r["inputs"]) for r in rows):
            raise ValueError(f"Changed gemm registration {key}")
        entry = evidence.setdefault(key, ["unverified"] * 5)
        if key[2] in (2, 3):
            entry[4] = "sampled gemm.reject " + ",".join(r["program"] for r in rows)
            continue
        fields = {0: "FP32 product", 2: "left and right gradients"}
        if key[2] == 0:
            fields[2] += " and prior output when supplied"
        if len(devices) > 1:
            fields[3] = ", ".join(f"{name}[{index}]" for name, index in devices)
        for col, detail in fields.items():
            programs = ",".join(r["program"] for r in rows)
            record = f"sampled gemm.{programs} {detail} ({LANES // 64} tiles per case)"
            entry[col] = record if entry[col] == "unverified" else entry[col] + " | " + record
