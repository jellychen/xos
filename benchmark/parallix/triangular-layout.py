"""Verify small factorizations, triangular solves and reverse sweeps from Warp CPU."""

import csv
from functools import cache
from hashlib import sha256
import io
from pathlib import Path
import runpy

HERE = Path(__file__).resolve().parent
VERIFY = runpy.run_path(str(HERE / "program-trace.py"))["verify_programs"]
KINDS = ("chol", "chol-upper", "chol-inplace", "chol-keep", "solve", "solve-vector",
         "solve-inplace", "solve-inplace-upper", "lower", "lower-vector", "lower-many",
         "lower-inplace", "upper", "upper-vector", "upper-inplace", "scalar", "pair", "wide", "chain", "seven")
OPERATIONS = ("tile_cholesky", "tile_cholesky_inplace", "tile_cholesky_solve", "tile_cholesky_solve_inplace",
              "tile_lower_solve", "tile_lower_solve_inplace", "tile_upper_solve", "tile_upper_solve_inplace")
TARGETS = (0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 4, 5, 6, 6, 7, 4, 0, 4, 4, 2)
OUTPUTS = (2, 2, 1, 1, 1, 1, 1, 1, 3, 3, 3, 1, 1, 1, 1, 3, 2, 3, 3, 1)
LANES, SEED = 256, 2855771
BATCHES = {"stress": (65536, 17938187, "3f859788c77e5d31ffbe9788fdd7586ac839563086a66fc633ae97280122adfc")}


@cache
def manifest():
    """Require all recorded solver overloads, retaining the input variants per registration."""
    data = (HERE / "triangular-samples.csv").read_bytes()
    if sha256(data).hexdigest() != "0df8758a4b39429eaf26ad7a030062e4d234d10e33e7a71cfd77825470c7e5b8":
        raise ValueError("Changed triangular trace")
    rows = list(csv.DictReader(io.StringIO(data.decode("ascii"))))
    if tuple(r["program"] for r in rows) != KINDS:
        raise ValueError("Incomplete triangular manifest")
    targets = {}
    for i, row in enumerate(rows):
        key = ("kernel", row["symbol"], int(row["ordinal"]))
        if key != ("kernel", "warp." + OPERATIONS[TARGETS[i]], 0):
            raise ValueError(f"Changed triangular overload {key}")
        targets.setdefault(key, []).append(row)
    return targets


@cache
def reference():
    """Pin the complete raw result table, including signed zeros."""
    data = (HERE / "triangular-reference.txt").read_bytes()
    if sha256(data).hexdigest() != "356a7a693ff103b2801eb2f29c976d5a9379077e60281ac60a573ca94f884430":
        raise ValueError("Changed triangular reference")
    lines = data.decode("ascii").splitlines()
    if len(lines) != 1 + 3 * len(KINDS) or lines[0] != f"{LANES} {SEED}":
        raise ValueError("Invalid triangular header")
    records = []
    for i, name in enumerate(KINDS):
        key, inputs, result = lines[1 + 3*i:4 + 3*i]
        values = result.split()
        if (key != name or len(inputs.split()) != 3 * LANES
                or len(values) != OUTPUTS[i] * LANES or any(not 0 <= int(v) < 2**32 for v in values)):
            raise ValueError(f"Invalid triangular reference {name}")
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
    devices = VERIFY(path, required, backends, "triangular", "PARALLIX_TRIANGULAR",
                     "Triangular checks passed", expected)
    # Each chain comparison is preceded by its own transfer and submission
    # counts. Require this exact interleaving to reject stale or appended rows.
    pending = []
    for name, index in devices:
        submissions = int(name not in {"CPU", "CPU JIT", "cpp-jit-llvm"})
        pending.extend([f"PARALLIX_SOLVE_TAPE,{name},{index},{lanes},{seed},{lanes*3},0,0,{submissions}",
                        f"PARALLIX_TRIANGULAR,{name},{index},chain"])
    observed = []
    with path.open(encoding="utf-8") as stream:
        for line in stream:
            if line.startswith("PARALLIX_SOLVE_TAPE"):
                observed.append(line.rstrip("\n"))
            elif line.startswith("PARALLIX_TRIANGULAR"):
                fields = line.split(",", 4)
                if fields[3] == "chain":
                    observed.append(",".join(fields[:4]))
    if observed != pending:
        raise ValueError("Invalid resident triangular report")
    return devices


def attach(signatures, evidence, devices):
    """Keep forward-only evidence separate from the two real Warp adjoints."""
    for key, rows in manifest().items():
        if any(signatures.get(key) != (r["signature"], r["inputs"]) for r in rows):
            raise ValueError(f"Changed triangular registration {key}")
        programs = ",".join(r["program"] for r in rows)
        entry = evidence.setdefault(key, ["unverified"] * 5)
        fields = {0: "result"}
        if key[1] == "warp.tile_cholesky":
            fields[2] = "stored triangle"
        elif key[1] == "warp.tile_lower_solve":
            fields[2] = "coefficient and RHS"
        if len(devices) > 1:
            fields[3] = ", ".join(f"{name}[{index}]" for name, index in devices)
        for col, detail in fields.items():
            record = f"sampled triangular.{programs} {detail} ({LANES // 64} systems per case)"
            entry[col] = record if entry[col] == "unverified" else entry[col] + " | " + record
