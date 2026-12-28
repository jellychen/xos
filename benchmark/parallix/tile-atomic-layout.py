"""Verify cooperative atomic updates and reverse sweeps from Warp CPU."""

import csv
from functools import cache
from hashlib import sha256
import io
from pathlib import Path
import runpy

HERE = Path(__file__).resolve().parent
VERIFY = runpy.run_path(str(HERE / "program-trace.py"))["verify_programs"]
KINDS = ("scalar", "short", "tuple", "plane", "unchecked", "cube", "hyper",
         "mapped", "rows", "columns", "middle", "last", "repeat")
ORDINALS = (1, 1) + (0,) * 11
OUTPUTS = (3,) * len(KINDS)
LANES, SEED = 512, 3543421
BATCHES = {"stress": (65536, 3210231507, "19c61113a66045d0884812655280e2e3570e89897bc0113aacba1737b14c98d8")}


@cache
def manifest():
    """Require all recorded tile atomic overloads, retaining the input variants per registration."""
    data = (HERE / "tile-atomic-samples.csv").read_bytes()
    if sha256(data).hexdigest() != "901f319a590310bed35814b474cb91d9d4682709a4c1f340f0503939af4d5ae7":
        raise ValueError("Changed tile-atomic trace")
    rows = list(csv.DictReader(io.StringIO(data.decode("ascii"))))
    if tuple(r["program"] for r in rows) != KINDS:
        raise ValueError("Incomplete tile-atomic manifest")
    targets = {}
    for i, row in enumerate(rows):
        key = ("kernel", row["symbol"], int(row["ordinal"]))
        if key != ("kernel", "warp.tile_atomic_add" if i < 7 else "warp.tile_atomic_add_indexed", ORDINALS[i]):
            raise ValueError(f"Changed tile-atomic overload {key}")
        targets.setdefault(key, []).append(row)
    return targets


@cache
def reference():
    """Pin the complete raw result table, including signed zeros."""
    data = (HERE / "tile-atomic-reference.txt").read_bytes()
    if sha256(data).hexdigest() != "707094e39b91d9a2970756276c048f0898247fc69653c97b3be4a1410b26b79a":
        raise ValueError("Changed tile-atomic reference")
    lines = data.decode("ascii").splitlines()
    if len(lines) != 1 + 3 * len(KINDS) or lines[0] != f"{LANES} {SEED}":
        raise ValueError("Invalid tile-atomic header")
    records = []
    for i, name in enumerate(KINDS):
        key, inputs, result = lines[1 + 3*i:4 + 3*i]
        values = result.split()
        if (key != name or len(inputs.split()) != 4 * LANES
                or len(values) != OUTPUTS[i] * LANES or any(not 0 <= int(v) < 2**32 for v in values)):
            raise ValueError(f"Invalid tile-atomic reference {name}")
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
    devices = VERIFY(path, required, backends, "tile-atomic", "PARALLIX_TILE_ATOMIC",
                     "Tile-atomic checks passed", expected)
    return devices


def attach(signatures, evidence, devices):
    """Verify the actual Warp signatures and record destination, prior values and contribution gradients."""
    for key, rows in manifest().items():
        if any(signatures.get(key) != (r["signature"], r["inputs"]) for r in rows):
            raise ValueError(f"Changed tile-atomic registration {key}")
        entry = evidence.setdefault(key, ["unverified"] * 5)
        fields = {0: "destination and previous values (per-slot order for repeat)", 2: "input gradient through doubled contributions"}
        if len(devices) > 1:
            fields[3] = ", ".join(f"{name}[{index}]" for name, index in devices)
        for col, detail in fields.items():
            programs = ",".join(r["program"] for r in rows)
            record = f"sampled tile-atomic.{programs} {detail} ({LANES // 64} tiles per case)"
            entry[col] = record if entry[col] == "unverified" else entry[col] + " | " + record
