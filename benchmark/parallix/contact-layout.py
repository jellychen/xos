"""Pin geometry inputs, closest-pair adjoints, overlaps and Warp overload resolution."""

import csv
from functools import cache
from hashlib import sha256
import io
from pathlib import Path
import runpy

HERE = Path(__file__).resolve().parent
VERIFY = runpy.run_path(str(HERE / "program-trace.py"))["verify_programs"]
KINDS = ("edges", "triangles32", "triangles64")
TARGETS = (("closest_point_edge_edge", 0), ("intersect_tri_tri", 0), ("intersect_tri_tri", 1))
INPUTS, OUTPUTS = (16, 18, 36), (16, 1, 1)
LANES, SEED = 257, 2855771
LARGE, LARGE_SEED = 65537, 17938187
LARGE_HASH = "24cca0ba20014e1a611caf7618e0aaf0868845ea15c7125cb255814868d3d79d"

BATCHES = {
    "stress": (LARGE, LARGE_SEED, LARGE_HASH),
    "million": (1_000_000, 4156216813, "5e9300414ae1bdab370862898e3d24e279509527562eecb86ee27cf770cc05a6"),
}


@cache
def manifest():
    """Require one independent runtime trace for each registered interface."""
    data = (HERE / "contact-samples.csv").read_bytes()
    if sha256(data).hexdigest() != "d77e16ea666561f67b242156e56e7890e11a3fcad156291901c1486c6e84579b":
        raise ValueError("Changed contact trace")
    rows = list(csv.DictReader(io.StringIO(data.decode("ascii"))))
    if tuple(r["program"] for r in rows) != KINDS:
        raise ValueError("Incomplete contact manifest")
    targets = {}
    for i, row in enumerate(rows):
        key = ("kernel", row["symbol"], int(row["ordinal"]))
        if key != ("kernel", "warp." + TARGETS[i][0], TARGETS[i][1]):
            raise ValueError(f"Changed contact overload {key}")
        targets[key] = row
    return targets


@cache
def reference():
    """Pin the complete raw result table, including signed zeros."""
    data = (HERE / "contact-reference.txt").read_bytes()
    if sha256(data).hexdigest() != "536c2f87aa4ed174a877e6adf99e16d4a8f63038a574b929b774acaefaf36a67":
        raise ValueError("Changed contact reference")
    lines = data.decode("ascii").splitlines()
    if len(lines) != 1 + 3 * len(KINDS) or lines[0] != f"{LANES} {SEED}":
        raise ValueError("Invalid contact header")
    records = []
    for i, name in enumerate(KINDS):
        key, inputs, result = lines[1 + 3*i:4 + 3*i]
        values = result.split()
        if (key != name or len(inputs.split()) != INPUTS[i] * LANES
                or len(values) != OUTPUTS[i] * LANES or any(not 0 <= int(v) < 2**32 for v in values)):
            raise ValueError(f"Invalid contact reference {name}")
        records.append(f"{name},{LANES},{SEED},{len(values)},0," + ",".join(values))
    return records


def verify(path, required, backends, *, batch="fixed"):
    """Require all input lanes, outputs and devices in reference order."""
    if batch == "fixed":
        expected = reference()
    else:
        lanes, seed, _ = BATCHES[batch]
        expected = [f"{name},{lanes},{seed},{OUTPUTS[i] * lanes},0" for i, name in enumerate(KINDS)]
    return VERIFY(path, required, backends, "contact", "PARALLIX_CONTACT", "Contact checks passed", expected)


def attach(signatures, evidence, devices):
    """Preserve the prior FP32 intersection probe and add independent adjoint evidence."""
    for key, row in manifest().items():
        if signatures.get(key) != (row["signature"], row["inputs"]):
            raise ValueError(f"Changed contact registration {key}")
        entry = evidence.setdefault(key, ["unverified"] * 5)
        fields = {0: "overlap"}
        if row["program"] == "edges":
            fields = {0: "s, t, distance", 2: "p, q, a, b, epsilon with three output seeds"}
        if len(devices) > 1:
            fields[3] = ", ".join(f"{name}[{index}]" for name, index in devices)
        for col, detail in fields.items():
            record = f"sampled contact.{row['program']} {detail} ({LANES} lanes)"
            entry[col] = record if entry[col] == "unverified" else entry[col] + " | " + record
