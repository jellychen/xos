"""Pin point query inputs, forward words, derivatives and Warp overload resolution."""

import csv
from functools import cache
from hashlib import sha256
import io
from pathlib import Path
import runpy

HERE = Path(__file__).resolve().parent
VERIFY = runpy.run_path(str(HERE / "program-trace.py"))["verify_programs"]
KINDS = ("point_no_sign", "furthest_point_no_sign", "point", "point_sign_normal",
         "point_sign_parity", "point_sign_winding_number")
CASES = tuple(name + suffix for name in KINDS for suffix in ("_value", "_out"))
LANES, SEED = 131, 670141
LARGE, LARGE_SEED = 16385, 9371456
LARGE_HASH = "e79c665e8c8a4490f1f6a71f4687d9aafb7e817e26cb46d94af5ac25a4a2fc06"


@cache
def manifest():
    """Require one independent runtime trace for each registered interface."""
    data = (HERE / "mesh-point-samples.csv").read_bytes()
    if sha256(data).hexdigest() != "4446615657e056c3fd61da7800cd265fa0bc6980ce3e20be4fad6cc950dd2584":
        raise ValueError("Changed mesh point trace")
    rows = list(csv.DictReader(io.StringIO(data.decode("ascii"))))
    if tuple(r["program"] for r in rows) != CASES:
        raise ValueError("Incomplete mesh point manifest")
    targets = {}
    for i, row in enumerate(rows):
        key = ("kernel", row["symbol"], int(row["ordinal"]))
        if key != ("kernel", "warp.mesh_query_" + KINDS[i//2], 1 - i%2):
            raise ValueError(f"Changed mesh point overload {key}")
        targets[key] = row
    return targets


@cache
def reference():
    """Read nine columns per query including all input gradients and all misses."""
    data = (HERE / "mesh-point-reference.txt").read_bytes()
    if sha256(data).hexdigest() != "a8257cefb2af2ab785d139db234c689b3fe1633c1dae61ddd2aad7570fd0cc04":
        raise ValueError("Changed mesh point reference")
    lines = data.decode("ascii").splitlines()
    if (len(lines) != 3 + 2 * len(CASES) or lines[0] != f"{LANES} {SEED}"
            or len(lines[1].split()) != 36 or len(lines[2].split()) != 6 * LANES):
        raise ValueError("Invalid mesh point inputs")
    records = []
    for i, name in enumerate(CASES):
        values = lines[4 + 2*i].split()
        if (lines[3 + 2*i] != name or len(values) != 9 * LANES
                or any(not 0 <= int(v) < 2**32 for v in values)):
            raise ValueError(f"Invalid mesh point reference {name}")
        records.append(f"{name},{LANES},{SEED},{len(values)},0," + ",".join(values))
    return records


def verify(path, required, backends, *, stress=False):
    """Verify every output on the fixed batch and per-program counters on the large one."""
    expected = ([f"{name},{LARGE},{LARGE_SEED},{9 * LARGE},0" for name in CASES]
                if stress else reference())
    return VERIFY(path, required, backends, "mesh point", "PARALLIX_POINT",
                  "Mesh point checks passed", expected)


def attach(signatures, evidence, devices):
    """Preserve earlier sign-only observations while adding complete UV pullbacks."""
    for key, row in manifest().items():
        if signatures.get(key) != (row["signature"], row["inputs"]):
            raise ValueError(f"Changed mesh point registration {key}")
        entry = evidence.setdefault(key, ["unverified"] * 5)
        columns = {0: "0 1 2 3 4", 2: "5 6 7 8"}
        if len(devices) > 1:
            columns[3] = ", ".join(f"{name}[{index}]" for name, index in devices)
        for column, field in columns.items():
            record = f"sampled mesh-point.{row['program']} {field} (131 lanes, UV seeds, position and limit)"
            entry[column] = record if entry[column] == "unverified" else entry[column] + " | " + record

