"""Verify per-lane ray results for both tree builds against the pinned Warp CPU run."""

import csv
from functools import cache
from hashlib import sha256
from pathlib import Path

HERE = Path(__file__).resolve().parent
LANES = 4097
WIDTH = 39
SEED = 347921
STAGES = ("host-result", "device-output")
SHA256 = "5ad7bd1df9b46b2361938fa6810fcb44a0cdb61a61a63e204a4975f168fdb69c"


@cache
def reference():
    """Pin the exact 39-column forward and Tape trace, including signed zeros."""
    data = (HERE / "ray-reference.txt").read_bytes()
    if sha256(data).hexdigest() != SHA256:
        raise ValueError("Modified ray reference")
    rows = [tuple(map(int, line.split())) for line in data.splitlines()]
    if len(rows) != LANES or any(len(row) != WIDTH or min(row) < 0 or max(row) >= 2**32 for row in rows):
        raise ValueError("Unexpected ray fixture shape")
    return rows


def verify(path, required, backends):
    """Reject partial runs, repeated adapters, unexpected stages and any changed word."""
    expected = reference()
    seen = set()
    stage = lane = 0
    with path.open(encoding="utf-8") as stream:
        for line in stream:
            if line.startswith("PARALLIX_RAY_WORDS,"):
                _, index, *fields = line.strip().split(",")
                if lane >= LANES or int(index) != lane:
                    raise ValueError(f"Incorrect ray lane order in {path}")
                if tuple(map(int, fields)) != expected[lane]:
                    raise ValueError(f"Warp ray mismatch in {path} at lane {lane}")
                lane += 1
            elif line.startswith("PARALLIX_RAY_STRESS,"):
                _, name, index, kind, seed, count, size, errors = line.strip().split(",")
                key = (name, int(index))
                if (name not in backends or key[1] < 0 or lane != LANES or STAGES[stage] != kind
                        or (int(seed), int(count), int(size), int(errors)) != (SEED, LANES, LANES * WIDTH, 0)):
                    raise ValueError(f"Invalid ray summary in {path}")
                if not stage:
                    if not seen and key != ("CPU", 0):
                        raise ValueError(f"Ray check needs CPU first in {path}")
                    if key in seen:
                        raise ValueError(f"Duplicate ray device in {path}")
                    current = key
                elif key != current:
                    raise ValueError(f"Different ray devices in {path}")
                else:
                    seen.add(key)
                stage = 1 - stage
                lane = 0
            elif "Ray mismatch" in line or line.startswith("Traceback (most recent call last)"):
                raise ValueError(f"Failed ray run in {path}")
    if lane or stage or not seen or not set(required) <= seen:
        raise ValueError(f"Incomplete ray evidence in {path}")
    return seen


def attach(signatures, evidence, bits):
    """Map both independently compiled ray forms and their common indexed mesh attributes."""
    seen = set()
    manifest = HERE / "ray-samples.csv"
    if sha256(manifest.read_bytes()).hexdigest() != "22802e439e7b635d10a7d3dabc4e05e155be69c10a8e9fed35fca064bce1ae78":
        raise ValueError("Changed ray column mapping")
    with manifest.open(encoding="utf-8") as source:
        for row in csv.DictReader(source):
            key = ("kernel", row["symbol"], int(row["ordinal"]))
            if key in seen or signatures.get(key) != (row["signature"], row["inputs"]):
                raise ValueError(f"Changed ray signature {key}")
            seen.add(key)
            record = evidence.setdefault(key, ["unverified", "unverified", "unverified", bits, "unverified"])
            for index, label in ((0, "columns"), (2, "gradient_columns")):
                fields = row[label]
                if not fields and index == 2:
                    continue
                columns = [int(i) for i in fields.split()]
                if (not columns or len(set(columns)) != len(columns)
                        or any(i not in range(WIDTH) or (9 <= i < 16 or 35 <= i) != (index == 2) for i in columns)):
                    raise ValueError(f"Unexpected ray sample columns {key}")
                sample = f"sampled ray.{row['stage']} {fields} (4097 lanes, indexed mesh)"
                record[index] = sample if record[index] == "unverified" else record[index] + " | " + sample
    if len(seen) != 9:
        raise ValueError("Incomplete ray manifest")
