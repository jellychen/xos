"""Pin spatial query inputs, hit sets, exhaustion and Warp overload resolution."""

import csv
from functools import cache
from hashlib import sha256
import io
from pathlib import Path
import runpy

HERE = Path(__file__).resolve().parent
VERIFY = runpy.run_path(str(HERE / "program-trace.py"))["verify_programs"]
KINDS = ("boxes", "mesh", "compat", "box_mesh", "sphere_mesh")
TARGETS = (("bvh_query_next", 4), ("mesh_query_next", 2), ("mesh_query_aabb_next", 2),
           ("mesh_query_next", 0), ("mesh_query_aabb_next", 1))
MODES = ("_direct", "_named", "_ir", "_raw_direct", "_raw_ir",
         "_device_direct", "_device_ir", "_device_raw_direct", "_device_raw_ir")
RESIDENT = ("_resident_direct", "_resident_ir", "_resident_raw_direct", "_resident_raw_ir")
REFIT = tuple("_refit" + suffix for suffix in RESIDENT)
LANES, SEED = 257, 1228705
LARGE, LARGE_SEED = 65537, 9638701
LARGE_HASH = "648d6079c82681d2d5e4411b3421df83af8164fb634f48e05cdff5b3e8107b6d"


@cache
def manifest():
    """Require one independent runtime trace for each registered interface."""
    data = (HERE / "cursor-samples.csv").read_bytes()
    if sha256(data).hexdigest() != "3c1d45dde2481a7b0b6b86267ed98ce465ed5566d8218988837bb5fbae50d1c3":
        raise ValueError("Changed cursor trace")
    rows = list(csv.DictReader(io.StringIO(data.decode("ascii"))))
    if tuple(r["program"] for r in rows) != KINDS:
        raise ValueError("Incomplete cursor manifest")
    targets = {}
    for i, row in enumerate(rows):
        key = ("kernel", row["symbol"], int(row["ordinal"]))
        if key != ("kernel", "warp." + TARGETS[i][0], TARGETS[i][1]):
            raise ValueError(f"Changed cursor overload {key}")
        targets[key] = row
    return targets


@cache
def reference(legacy=False, resident=False, refit=False):
    """Pin all three output fields for the typed and named calls."""
    data = (HERE / "cursor-reference.txt").read_bytes()
    if sha256(data).hexdigest() != "306bf37b7489ce798db14c3128e6817f9986807af2ae0ff9501df2eb4a78fdc5":
        raise ValueError("Changed cursor reference")
    lines = data.decode("ascii").splitlines()
    if (len(lines) != 3 + 2 * len(KINDS) or lines[0] != f"{LANES} {SEED} 19"
            or len(lines[1].split()) != 171 or len(lines[2].split()) != 8 * LANES):
        raise ValueError("Invalid cursor inputs")
    records = []
    for i, name in enumerate(KINDS):
        values = lines[4 + 2*i].split()
        if (lines[3 + 2*i] != name or len(values) != 3 * LANES
                or any(not 0 <= int(v) < 2**32 for v in values)):
            raise ValueError(f"Invalid cursor reference {name}")
        for mode in (REFIT if refit else RESIDENT if resident else MODES[:2] if legacy else MODES):
            records.append(f"{name}{mode},{LANES},{SEED},{len(values)},0," + ",".join(values))
    return records


def verify(path, required, backends, *, stress=False, legacy=False, resident=False, refit=False):
    """Verify every output on the fixed batch and per-program counters on the large one."""
    modes = REFIT if refit else RESIDENT if resident else MODES[:2] if legacy else MODES
    cases = tuple(name + suffix for name in KINDS for suffix in modes)
    expected = ([f"{name},{LARGE},{LARGE_SEED},{3 * LARGE},0" for name in cases]
                if stress else reference(legacy, resident, refit))
    return VERIFY(path, required, backends, "cursor", "PARALLIX_CURSOR",
                  "Cursor checks passed", expected)


def attach(signatures, evidence, devices):
    """Add one forward observation per Warp registration, without double counting modes."""
    for key, row in manifest().items():
        if key in evidence or signatures.get(key) != (row["signature"], row["inputs"]):
            raise ValueError(f"Duplicate or changed cursor registration {key}")
        prefix = f"sampled cursor.{row['program']} "
        entry = [prefix + "mask, visits, exhaustion (257 lanes, direct and named)"] + ["unverified"] * 4
        if len(devices) > 1:
            entry[3] = prefix + ", ".join(f"{name}[{index}]" for name, index in devices)
        evidence[key] = entry
