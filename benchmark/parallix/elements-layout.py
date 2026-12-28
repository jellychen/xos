"""Verify multidimensional element gathers and reverse sweeps from Warp CPU."""

import csv
from functools import cache
from hashlib import sha256
import io
from pathlib import Path
import runpy

HERE = Path(__file__).resolve().parent
VERIFY = runpy.run_path(str(HERE / "program-trace.py"))["verify_programs"]
KINDS = ("vector", "row", "component", "matrix", "scalar")
ORDINALS = (4, 4, 4, 5, 4)
OUTPUTS = (4, 9, 7, 7, 2)
LANES, SEED = 512, 3967129
BATCHES = {"stress": (65536, 2720310323, "33501e42e64acbf7906193681fa08a01737a306bfe72e5e5a968907b9e108f40")}


@cache
def manifest():
    """Require all recorded element extraction overloads, retaining the input variants per registration."""
    data = (HERE / "elements-samples.csv").read_bytes()
    if sha256(data).hexdigest() != "a7b124a84c1bdd0c5e4377d9916e35f757b10033bbd5354d441c358c51941b26":
        raise ValueError("Changed elements trace")
    rows = list(csv.DictReader(io.StringIO(data.decode("ascii"))))
    if tuple(r["program"] for r in rows) != KINDS:
        raise ValueError("Incomplete elements manifest")
    targets = {}
    for i, row in enumerate(rows):
        key = ("kernel", row["symbol"], int(row["ordinal"]))
        if key != ("kernel", "warp.tile_extract", ORDINALS[i]):
            raise ValueError(f"Changed elements overload {key}")
        targets.setdefault(key, []).append(row)
    return targets


@cache
def reference():
    """Pin the complete raw result table, including signed zeros."""
    data = (HERE / "elements-reference.txt").read_bytes()
    if sha256(data).hexdigest() != "0bf10a86a8195c88c211495808ebe02ff737902ec4fb1abed67a6fa3dd79d934":
        raise ValueError("Changed elements reference")
    lines = data.decode("ascii").splitlines()
    if len(lines) != 1 + 3 * len(KINDS) or lines[0] != f"{LANES} {SEED}":
        raise ValueError("Invalid elements header")
    records = []
    for i, name in enumerate(KINDS):
        key, inputs, result = lines[1 + 3*i:4 + 3*i]
        values = result.split()
        if (key != name or len(inputs.split()) != OUTPUTS[i] * LANES
                or len(values) != OUTPUTS[i] * LANES or any(not 0 <= int(v) < 2**32 for v in values)):
            raise ValueError(f"Invalid elements reference {name}")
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
    devices = VERIFY(path, required, backends, "elements", "PARALLIX_ELEMENTS",
                     "Elements checks passed", expected)
    return devices


def attach(signatures, evidence, devices):
    """Verify the actual Warp signatures and record all selected components."""
    for key, rows in manifest().items():
        if any(signatures.get(key) != (r["signature"], r["inputs"]) for r in rows):
            raise ValueError(f"Changed elements registration {key}")
        entry = evidence.setdefault(key, ["unverified"] * 5)
        fields = {0: "selected output", 2: "scattered input cotangent"}
        if len(devices) > 1:
            fields[3] = ", ".join(f"{name}[{index}]" for name, index in devices)
        for col, detail in fields.items():
            programs = ",".join(r["program"] for r in rows)
            record = f"sampled elements.{programs} {detail} ({LANES // 64} tiles per case)"
            entry[col] = record if entry[col] == "unverified" else entry[col] + " | " + record
