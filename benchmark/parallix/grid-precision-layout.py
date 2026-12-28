"""Pin Warp hash grid registrations and validate complete ordered traversal evidence."""

import csv
from functools import cache
from hashlib import sha256
import io
from pathlib import Path
import runpy

HERE = Path(__file__).resolve().parent
VERIFY = runpy.run_path(str(HERE / "program-trace.py"))["verify_programs"]
FORMATS = ("f4", "f2", "f8")
CASES = tuple(f"{fmt}_{grouped}_{filtered}" for fmt in FORMATS for grouped in (1, 0) for filtered in (0, 1))
LANES, SEED = 67, 1586001091
LARGE, LARGE_SEED = 8193, 376259045
LARGE_HASH = "476256dce3f7010f50808bdd4430c6282bb06011fa903d608acb960fe14b87fb"


@cache
def manifest():
    """Validate traced overloads from the first launch of each typed kernel."""
    data = (HERE / "grid-precision-samples.csv").read_bytes()
    if sha256(data).hexdigest() != "a0e78161db3401df9daa663372ae547a99c40ce41226ad705fa4a171b676ab93":
        raise ValueError("Changed grid signature trace")
    rows = list(csv.DictReader(io.StringIO(data.decode("ascii"))))
    targets = {}
    for row in rows:
        key = ("kernel", row["symbol"], int(row["ordinal"]))
        targets.setdefault(key, []).append(row)
    if len(targets) != 10 or len(rows) != 18:
        raise ValueError("Incomplete grid manifest")
    return targets


@cache
def reference():
    """Validate all columns and rebuild the exact raw result sequence."""
    data = (HERE / "grid-precision-reference.txt").read_bytes()
    if sha256(data).hexdigest() != "87ef1e30f694eb55105ba6c5380b09c0c1526787cebfd1d194e41e2047e9f438":
        raise ValueError("Changed grid precision fixture")
    lines = data.decode("ascii").splitlines()
    if len(lines) != 7 * len(CASES):
        raise ValueError("Missing grid programs")
    records = []
    for i, name in enumerate(CASES):
        width = 2 if name.startswith("f8") else 1
        columns = (3 * width * 37, 37, 3 * width * LANES, width * LANES, LANES, 42 * LANES)
        if lines[7*i] != f"{name} 37 {LANES} {SEED}":
            raise ValueError("Changed grid case order")
        for j, size in enumerate(columns):
            words = lines[7*i+j+1].split()
            if len(words) != size or any(not 0 <= int(w) < 2**32 for w in words):
                raise ValueError("Invalid grid reference data")
        records.append(f"{name},37,{LANES},{SEED},{42 * LANES},0," + ",".join(words))
    return records


def verify(path, required, backends, *, stress=False):
    """Keep stress counters separate from the raw results used for coverage."""
    expected = ([f"{name},113,{LARGE},{LARGE_SEED},{118 * LARGE},0" for name in CASES]
                if stress else reference())
    return VERIFY(path, required, backends, "grid precision", "PARALLIX_GRID",
                  "Grid precision checks passed", expected)


def attach(signatures, evidence, devices):
    """Only link the ten exact registrations measured in the fixed trace."""
    bits = "sampled " + ", ".join(f"{name}[{index}]" for name, index in devices) if len(devices) > 1 else "unverified"
    for key, rows in manifest().items():
        if key in evidence or any(signatures.get(key) != (r["signature"], r["inputs"]) for r in rows):
            raise ValueError(f"Changed or duplicated grid overload {key}")
        programs = " ".join(r["program"] for r in rows)
        sample = f"sampled grid-precision.{key[1]} {programs} (67 queries, candidate order and exhausted cursor)"
        evidence[key] = [sample, "unverified", "unverified", bits, "unverified"]
