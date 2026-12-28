"""Validate native CPU evidence independently of portable adapter traces."""

import csv
from functools import cache
import hashlib
from pathlib import Path

HERE = Path(__file__).resolve().parent
HOSTS = {"CPU", "CPU JIT", "cpp-jit-llvm"}
SEED = 735219
LANES = 4097
# These exact CPU fixtures were produced by Warp 1.20.1 on Apple silicon.
EDGE_SEED = 3374051817
POLAR_SEED = 3070241603
DIGESTS = {
    (LANES, POLAR_SEED): "67a99f435895eea488f361bf96df48d511c507580c0e8894e5d4fd7735bea11c",
    (LANES, EDGE_SEED): "0c97dbb6c2bdc2fd256e16ee3861b40779358dd94362b7f5b1e132151659b71c",
    (LANES, SEED): "4a2aae01d23e25b3260d80ca6f852258dd03563407c6d91c52605c24a18324a1",
    (65536, 3921467951): "aaa7dbf4e4856bf2d7dc4ff8e77336da26e654cafe5a1dc3be3f7e2d8b36a29e",
    (1000000, 2198741293): "2826aeef487ffa00c52d4708194a393092b0d38ad972ccb6deb19768c292df1b",
}


def generic_ordinal(name):
    """Select the generic scalar or floating overload after the concrete type family."""
    return 12 if name in "add sub mul div mod neg pos abs clamp max min".split() else 4


def pinned(filename, digest):
    """Refuse a changed registration map or a changed Tape result."""
    data = (HERE / filename).read_bytes()
    if hashlib.sha256(data).hexdigest() != digest:
        raise ValueError(f"Changed scalar fixture {filename}")
    return data.decode("ascii").splitlines()


@cache
def manifest():
    """Map each resolved overload to its output and all three input adjoints."""
    rows = list(csv.DictReader(pinned("scalar-adjoint-samples.csv",
                                    "92a30dded7ba9da09558ff26744f1bd4dc79b803b1ba89806c78b7bc800939c9")))
    columns = [int(row[field]) for row in rows for field in ("value", "dx", "dy", "dt")]
    if len({row["symbol"] for row in rows}) != 38 or columns != list(range(152)):
        raise ValueError("Incomplete scalar registration map")
    return rows


@cache
def reference():
    """Use canonical unsigned decimal words to preserve zeros and NaN payloads."""
    rows = pinned("scalar-adjoint-reference.txt",
                  "684b5d1aa0e6b6b3abda784cc2827377907676bfd65758b397643491ac6b1a75")
    if len(rows) != LANES or any(row.count(" ") != 151 for row in rows):
        raise ValueError("Incomplete scalar reference")
    return tuple(f"PARALLIX_SCALAR_WORDS,{i}," + row.replace(" ", ",") for i, row in enumerate(rows))


def verify(path, required, *, generic=False):
    """Check a complete ordered series of raw words, totals and one completion marker."""
    rows = reference()
    names = [row["symbol"].removeprefix("warp.") for row in manifest()]
    devices = set()
    current = None
    lane = op = 0
    passed = False
    with path.open(encoding="utf-8") as source:
        for line in source:
            line = line.rstrip("\n")
            if line.startswith("PARALLIX_GENERIC") and not generic:
                raise ValueError("Cannot count generic Tape as ordinary scalar evidence")
            if line.startswith(("Scalar mismatch", "Scalar difference", "Traceback (most recent call last)")):
                raise ValueError("Failed scalar run")
            if line == "Scalar adjoint checks passed":
                if passed or not devices or lane or op:
                    raise ValueError("Invalid scalar completion")
                passed = True
            elif line.startswith("PARALLIX_SCALAR_WORDS,"):
                if passed or lane == LANES or line != rows[lane]:
                    raise ValueError(f"Warp scalar mismatch at lane {lane}")
                lane += 1
            elif line.startswith("PARALLIX_SCALAR_ADJOINT,"):
                fields = line.split(",")
                if len(fields) != 11 or fields[2] not in HOSTS or fields[3] != "0":
                    raise ValueError("Invalid scalar device")
                device = (fields[2], 0)
                if not devices and device != ("CPU", 0):
                    raise ValueError("Require scalar CPU first")
                if device in devices or (current and current != device):
                    raise ValueError("Unexpected scalar device")
                expected = ["host", device[0], "0", str(SEED), str(LANES), names[op], "0", "0", "0", "0"]
                if passed or lane != LANES or fields[1:] != expected:
                    raise ValueError("Invalid scalar summary")
                current = device
                op += 1
                if op == len(names):
                    devices.add(device)
                    current = None
                    lane = op = 0
            elif line.startswith("PARALLIX_SCALAR"):
                raise ValueError("Malformed scalar log")
    if not passed or not all(device in devices for device in required if device[0] in HOSTS):
        raise ValueError("Incomplete scalar evidence")
    return devices


def generic_selection():
    """Require the exact generic Warp compilation and fixed-input Tape digest."""
    lines = []
    for row in manifest():
        name = row["symbol"][5:]
        lines.append(f"PARALLIX_GENERIC_TAPE,{name},{generic_ordinal(name)},float32")
    lines.append(f"PARALLIX_GENERIC_FIXTURE,{SEED},{LANES},{DIGESTS[LANES, SEED]}")
    return lines


def verify_generic(path, required):
    """Accept only generic Warp selections followed by the independently checked host run."""
    markers = []
    with path.open(encoding="utf-8") as stream:
        for line in stream:
            if line.startswith("PARALLIX_SCALAR"):
                break
            if line.startswith("PARALLIX_GENERIC"):
                markers.append(line.rstrip("\n"))
        if markers != generic_selection() or any(line.startswith("PARALLIX_GENERIC") for line in stream):
            raise ValueError("Missing or changed generic Tape selections")
    return verify(path, required, generic=True)


def attach(signatures, evidence, devices, *, generic=False):
    """Keep host-only results separate from the independently observed portable samples."""
    adapters = ", ".join(f"{name}[{index}]" for name, index in sorted(devices))
    for row in manifest():
        ordinal = generic_ordinal(row["symbol"][5:]) if generic else int(row["ordinal"])
        key = ("kernel", row["symbol"], ordinal)
        inputs = row["inputs"]
        if generic:
            bound = "Scalar" if ordinal == 12 else "Float"
            inputs = inputs.replace("float32", f"warp._src.types.{bound}")
        if signatures.get(key) != (row["signature"], inputs):
            raise ValueError(f"Changed scalar signature {key}")
        record = evidence.setdefault(key, ["unverified"] * 5)
        observations = {0: row["value"], 2: " ".join(row[k] for k in ("dx", "dy", "dt"))}
        if len(devices) > 1:
            observations[3] = adapters
        for index, text in observations.items():
            sample = (f"sampled generic-tape.host {text} (explicit float32)" if generic else
                      f"sampled scalar-adjoint.host {text}")
            record[index] = sample if record[index] == "unverified" else f"{record[index]} | {sample}"
