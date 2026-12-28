"""Verify array conditions and reverse sweeps from Warp CPU."""

import csv
from functools import cache
from hashlib import sha256
import io
from pathlib import Path
import runpy

HERE = Path(__file__).resolve().parent
VERIFY = runpy.run_path(str(HERE / "program-trace.py"))["verify_programs"]
KINDS = ("absent", "empty", "borrowed", "zeros", "dense")
OUTPUTS = (4, 10, 4, 10, 4)
LANES, SEED = 513, 937251
BATCHES = {"stress": (65537, 3141592653, "fc1d2c3d55999b3475915da7fc1e9ed5d8a5044ad3c2dcacfa6cf0f7c2c82638")}


@cache
def manifest():
    """Require all recorded array condition overloads, retaining the input variants per registration."""
    data = (HERE / "presence-samples.csv").read_bytes()
    if sha256(data).hexdigest() != "49670d7a0bce8dee546872e7a3275eb709a8cd4b133ad7e30ec76ec4e4eb0102":
        raise ValueError("Changed presence trace")
    rows = list(csv.DictReader(io.StringIO(data.decode("ascii"))))
    if tuple(r["program"] for r in rows) != tuple(k for k in KINDS for _ in range(2)):
        raise ValueError("Incomplete presence manifest")
    targets = {}
    for i, row in enumerate(rows):
        key = ("kernel", row["symbol"], int(row["ordinal"]))
        if key != ("kernel", ("warp.unot", "warp.where")[i % 2], 9):
            raise ValueError(f"Changed presence overload {key}")
        targets.setdefault(key, []).append(row)
    return targets


@cache
def reference():
    """Pin the complete raw result table, including signed zeros."""
    data = (HERE / "presence-reference.txt").read_bytes()
    if sha256(data).hexdigest() != "1e3eaa5af759715c424f7fbd1867e1072a85c7fc0643ac293568091ca7d8eaac":
        raise ValueError("Changed presence reference")
    lines = data.decode("ascii").splitlines()
    if len(lines) != 1 + 3 * len(KINDS) or lines[0] != f"{LANES} {SEED}":
        raise ValueError("Invalid presence header")
    records = []
    for i, name in enumerate(KINDS):
        key, inputs, result = lines[1 + 3*i:4 + 3*i]
        values = result.split()
        if (key != name or len(inputs.split()) != (OUTPUTS[i] - 1) * LANES
                or len(values) != OUTPUTS[i] * LANES or any(not 0 <= int(v) < 2**32 for v in values)):
            raise ValueError(f"Invalid presence reference {name}")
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
    devices = VERIFY(path, required, backends, "presence", "PARALLIX_PRESENCE",
                     "Presence checks passed", expected)
    return devices


def attach(signatures, evidence, devices):
    """Verify the actual Warp signatures and record branch outputs and gradients."""
    for key, rows in manifest().items():
        if any(signatures.get(key) != (r["signature"], r["inputs"]) for r in rows):
            raise ValueError(f"Changed presence registration {key}")
        entry = evidence.setdefault(key, ["unverified"] * 5)
        fields = {0: "negated presence" if key[1] == "warp.unot" else "selected branch"}
        if key[1] == "warp.where":
            fields[2] = "both branch gradients"
        if len(devices) > 1:
            fields[3] = ", ".join(f"{name}[{index}]" for name, index in devices)
        for col, detail in fields.items():
            programs = ",".join(r["program"] for r in rows)
            record = f"sampled presence.{programs} {detail} ({LANES} lanes per case)"
            entry[col] = record if entry[col] == "unverified" else entry[col] + " | " + record
