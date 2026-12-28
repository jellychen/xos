"""Verify complex transforms and reverse sweeps from Warp CPU."""

import csv
from functools import cache
from hashlib import sha256
import io
from pathlib import Path
import runpy

HERE = Path(__file__).resolve().parent
VERIFY = runpy.run_path(str(HERE / "program-trace.py"))["verify_programs"]
SHAPES = ("1x1", "3x2", "2x4", "2x2x8", "1x3x16", "2x32", "1x64",
          "4x3", "2x5", "1x2x7", "2x9", "2x15", "1x17", "1x31", "1x63")
KINDS = tuple(f"{mode}-{shape}" for shape in SHAPES for mode in ("fft", "ifft"))
OPERATIONS = ("tile_fft", "tile_ifft")
OUTPUTS = (4,) * len(KINDS)
LANES, SEED = 512, 9650911
BATCHES = {"stress": (65536, 179410231, "7215ea21073440d94b69b4110ea94a52f699b01066f7045d58bf5858a6d39016")}


@cache
def manifest():
    """Require all recorded complex transform overloads, retaining the input variants per registration."""
    data = (HERE / "spectrum-samples.csv").read_bytes()
    if sha256(data).hexdigest() != "33709e85202cdefba16d25fdb72c03e0c3239eab34777183b22041697f396b87":
        raise ValueError("Changed spectrum trace")
    rows = list(csv.DictReader(io.StringIO(data.decode("ascii"))))
    if tuple(r["program"] for r in rows) != KINDS:
        raise ValueError("Incomplete spectrum manifest")
    targets = {}
    for i, row in enumerate(rows):
        key = ("kernel", row["symbol"], int(row["ordinal"]))
        if key != ("kernel", "warp." + OPERATIONS[i % 2], 0):
            raise ValueError(f"Changed spectrum overload {key}")
        targets.setdefault(key, []).append(row)
    return targets


@cache
def reference():
    """Pin the complete raw result table, including signed zeros."""
    data = (HERE / "spectrum-reference.txt").read_bytes()
    if sha256(data).hexdigest() != "08cd36caaaf2f8715601133e61aea2d84f5532e0f2a98e00079e931a9766ad0a":
        raise ValueError("Changed spectrum reference")
    lines = data.decode("ascii").splitlines()
    if len(lines) != 1 + 3 * len(KINDS) or lines[0] != f"{LANES} {SEED}":
        raise ValueError("Invalid spectrum header")
    records = []
    for i, name in enumerate(KINDS):
        key, inputs, result = lines[1 + 3*i:4 + 3*i]
        values = result.split()
        if (key != name or len(inputs.split()) != 4 * LANES
                or len(values) != OUTPUTS[i] * LANES or any(not 0 <= int(v) < 2**32 for v in values)):
            raise ValueError(f"Invalid spectrum reference {name}")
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
    devices = VERIFY(path, required, backends, "spectrum", "PARALLIX_SPECTRUM",
                     "Spectrum checks passed", expected)
    return devices


def attach(signatures, evidence, devices):
    """Verify the actual Warp signatures and record both complex components."""
    for key, rows in manifest().items():
        if any(signatures.get(key) != (r["signature"], r["inputs"]) for r in rows):
            raise ValueError(f"Changed spectrum registration {key}")
        entry = evidence.setdefault(key, ["unverified"] * 5)
        fields = {0: "complex output", 2: "complex input cotangent"}
        if len(devices) > 1:
            fields[3] = ", ".join(f"{name}[{index}]" for name, index in devices)
        for col, detail in fields.items():
            programs = ",".join(r["program"] for r in rows)
            record = f"sampled spectrum.{programs} {detail} ({LANES // 64} tiles per case)"
            entry[col] = record if entry[col] == "unverified" else entry[col] + " | " + record
