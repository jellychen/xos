"""Verify raw typed stack slots, payloads and shaped draws from Warp CPU."""

import csv
from functools import cache
from hashlib import sha256
import io
from pathlib import Path
import runpy

HERE = Path(__file__).resolve().parent
VERIFY = runpy.run_path(str(HERE / "program-trace.py"))["verify_programs"]
KINDS = ("int32", "uint32", "float32", "float16", "bfloat16", "float64", "int64",
         "uint64", "int16", "uint16", "int8", "uint8", "random")
TARGETS = (("tile_stack", 0), ("tile_stack_push", 0), ("tile_stack_pop", 0),
           ("tile_stack_count", 0), ("tile_stack_clear", 0), ("tile_randi", 0),
           ("tile_randi", 2), ("tile_randf", 0), ("tile_randf", 2))
INPUTS = (3, 3, 3, 3, 3, 5, 5, 5, 3, 3, 3, 3, 1)
OUTPUTS = (14, 14, 14, 14, 14, 17, 17, 17, 14, 14, 14, 14, 4)
LANES, SEED = 192, 2855771
BATCHES = {"stress": (65536, 17938187, "2858b5b0c0fbc9bafeb8c89058e77692951f82deddbdd000e607cbf7c9f41b72")}


@cache
def manifest():
    """Require the stack and random overloads selected by the Warp compiler."""
    data = (HERE / "tile-state-samples.csv").read_bytes()
    if sha256(data).hexdigest() != "1c62d8f26e7aec582cd55b7fed7c5a3024162aac5688c19c6548c6af05092803":
        raise ValueError("Changed tile-state trace")
    rows = list(csv.DictReader(io.StringIO(data.decode("ascii"))))
    if tuple(r["program"] for r in rows) != ("int32",) * 5 + ("random",) * 4:
        raise ValueError("Incomplete tile-state manifest")
    targets = {}
    for i, row in enumerate(rows):
        key = ("kernel", row["symbol"], int(row["ordinal"]))
        if key != ("kernel", "warp." + TARGETS[i][0], TARGETS[i][1]):
            raise ValueError(f"Changed tile-state overload {key}")
        targets[key] = row
    return targets


@cache
def reference():
    """Pin the complete raw result table, including signed zeros."""
    data = (HERE / "tile-state-reference.txt").read_bytes()
    if sha256(data).hexdigest() != "89688cb0811569aa5a5afe655eed68f33db99fef363ae5cff4b1c4acd2f15772":
        raise ValueError("Changed tile-state reference")
    lines = data.decode("ascii").splitlines()
    if len(lines) != 1 + 3 * len(KINDS) or lines[0] != f"{LANES} {SEED}":
        raise ValueError("Invalid tile-state header")
    records = []
    for i, name in enumerate(KINDS):
        key, inputs, result = lines[1 + 3*i:4 + 3*i]
        values = result.split()
        if (key != name or len(inputs.split()) != INPUTS[i] * LANES
                or len(values) != OUTPUTS[i] * LANES or any(not 0 <= int(v) < 2**32 for v in values)):
            raise ValueError(f"Invalid tile-state reference {name}")
        records.append(f"{name},{LANES},{SEED},{len(values)},0," + ",".join(values))
    return records


def verify(path, required, backends, *, batch="fixed"):
    """Require all input lanes, outputs and devices in reference order."""
    if batch == "fixed":
        expected = reference()
    else:
        lanes, seed, _ = BATCHES[batch]
        expected = [f"{name},{lanes},{seed},{OUTPUTS[i] * lanes},0" for i, name in enumerate(KINDS)]
    return VERIFY(path, required, backends, "tile state", "PARALLIX_TILE_STATE", "Tile state checks passed", expected)


def attach(signatures, evidence, devices):
    """Attach only observed forward results and their execution devices."""
    for key, row in manifest().items():
        if signatures.get(key) != (row["signature"], row["inputs"]):
            raise ValueError(f"Changed tile-state registration {key}")
        entry = evidence.setdefault(key, ["unverified"] * 5)
        fields = {0: "slot order and raw payloads in 12 formats" if row["program"] == "int32"
                  else "shaped per-lane draws"}
        if len(devices) > 1:
            fields[3] = ", ".join(f"{name}[{index}]" for name, index in devices)
        for col, detail in fields.items():
            record = f"sampled tile-state.{row['program']} {detail} ({LANES} lanes)"
            entry[col] = record if entry[col] == "unverified" else entry[col] + " | " + record
