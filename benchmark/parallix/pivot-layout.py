"""Verify pivoted LU and LDLT factorizations and reverse sweeps from Warp CPU."""

import csv
from functools import cache
from hashlib import sha256
import io
from pathlib import Path
import runpy

HERE = Path(__file__).resolve().parent
VERIFY = runpy.run_path(str(HERE / "program-trace.py"))["verify_programs"]
MODES = ("lu", "lower", "upper")
KINDS = tuple(f"{mode}-{n}" for n in (*range(1, 9), "singular") for mode in MODES)
OPERATIONS = ("tile_lu", "tile_ldlt", "tile_ldlt")
OUTPUTS = (4,) * 24 + (3,) * 3
LANES, SEED = 512, 4271963
BATCHES = {"stress": (65536, 4279618739, "4e80302c57ac76cc19e3861690264a2fcc05d8c9eb45ab9bd07b694b171f24ee")}


@cache
def manifest():
    """Require all recorded solver overloads, retaining the input variants per registration."""
    data = (HERE / "pivot-samples.csv").read_bytes()
    if sha256(data).hexdigest() != "77932970a2b2df09624a0025e506ddaa9a8b1a72070084d2ccd3d30d03a72e5d":
        raise ValueError("Changed pivot trace")
    rows = list(csv.DictReader(io.StringIO(data.decode("ascii"))))
    if tuple(r["program"] for r in rows) != KINDS:
        raise ValueError("Incomplete pivot manifest")
    targets = {}
    for i, row in enumerate(rows):
        key = ("kernel", row["symbol"], int(row["ordinal"]))
        if key != ("kernel", "warp." + OPERATIONS[i % 3], 0):
            raise ValueError(f"Changed pivot overload {key}")
        targets.setdefault(key, []).append(row)
    return targets


@cache
def reference():
    """Pin the complete raw result table, including signed zeros."""
    data = (HERE / "pivot-reference.txt").read_bytes()
    if sha256(data).hexdigest() != "6619f81898a8e5ce0f181f7173373b7842a99e80f400c18327990b435ba8bc6c":
        raise ValueError("Changed pivot reference")
    lines = data.decode("ascii").splitlines()
    if len(lines) != 1 + 3 * len(KINDS) or lines[0] != f"{LANES} {SEED}":
        raise ValueError("Invalid pivot header")
    records = []
    for i, name in enumerate(KINDS):
        key, inputs, result = lines[1 + 3*i:4 + 3*i]
        values = result.split()
        if (key != name or len(inputs.split()) != 2 * LANES
                or len(values) != OUTPUTS[i] * LANES or any(not 0 <= int(v) < 2**32 for v in values)):
            raise ValueError(f"Invalid pivot reference {name}")
        records.append(f"{name},{LANES},{SEED},{len(values)},0," + ",".join(values))
    return records


def verify(path, required, backends, *, batch="fixed"):
    """Require all input lanes, outputs and devices in reference order."""
    if batch == "fixed":
        lanes, seed = LANES, SEED
        expected = reference()
    else:
        lanes, seed, _ = BATCHES[batch]
        expected = [f"{name},{lanes},{seed},{OUTPUTS[i] * lanes},0" for i, name in enumerate(KINDS)]
    devices = VERIFY(path, required, backends, "pivot", "PARALLIX_PIVOT",
                     "Pivot checks passed", expected)
    return devices


def attach(signatures, evidence, devices):
    """Keep forward-only evidence separate from the two real Warp adjoints."""
    for key, rows in manifest().items():
        if any(signatures.get(key) != (r["signature"], r["inputs"]) for r in rows):
            raise ValueError(f"Changed pivot registration {key}")
        entry = evidence.setdefault(key, ["unverified"] * 5)
        fields = {0: "factors, signed swaps and info", 2: "matrix cotangent on nonsingular systems"}
        if len(devices) > 1:
            fields[3] = ", ".join(f"{name}[{index}]" for name, index in devices)
        for col, detail in fields.items():
            programs = ",".join(r["program"] for r in rows if col != 2 or not r["program"].endswith("-singular"))
            record = f"sampled pivot.{programs} {detail} ({LANES // 64} systems per case)"
            entry[col] = record if entry[col] == "unverified" else entry[col] + " | " + record
