"""Describe active view adjoints separately from ordinary arrays and Tape."""

from functools import cache
from hashlib import sha256
from pathlib import Path
import runpy

HERE = Path(__file__).resolve().parent
VERIFY = runpy.run_path(str(HERE / "program-trace.py"))["verify_programs"]
DIRECT = runpy.run_path(str(HERE / "atomic-adjoint-layout.py"))
LANES, UNIQUE = DIRECT["LANES"], DIRECT["UNIQUE"]
FAMILIES = ("indexedarray", "fabricarray", "indexedfabricarray")
OPS = DIRECT["OPS"][:2]
SEED = 1765162039


def programs():
    """Skip generic fallbacks and higher Fabric ranks that cannot compile."""
    for k, family in enumerate(FAMILIES):
        for j, key in enumerate(DIRECT["INDICES"][:11 if not k else 9]):
            rank = 1 if j < 8 else j - 6
            ordinal = 12 * (k + 1) + j + (rank > 1)
            size = LANES * (3 if k else 1 << (rank - 1))
            for op in OPS:
                yield f"{family}.{key}.{op}", family, key, rank, op, ordinal, size


def widths(rank, size):
    """Inputs include coordinates, primal storage and nonzero physical cotangents."""
    return (rank + 1) * LANES + 2 * size, UNIQUE + size + LANES, LANES * 3


@cache
def reference():
    """Require one complete fixed fixture including both live controls for every registration."""
    data = (HERE / "atomic-view-reference.txt").read_bytes()
    if sha256(data).hexdigest() != "a18c3d09b6234281fcb804266de8a96e8868d35e51b261fe6041697bf6c24fec":
        raise ValueError("Changed atomic view Warp fixture")
    return read_cases(data, SEED)


def read_cases(data, seed):
    """Decode a separate generated batch without allowing it into the fixed inventory."""
    cases = []
    for line, (label, _, _, rank, _, _, size) in zip(data.decode("ascii").splitlines(), programs(), strict=True):
        inputs, outputs, gradients = widths(rank, size)
        name, run, *values = line.split()
        if (name != label or run != str(seed) or len(values) != inputs + outputs + gradients
                or any(not 0 <= int(word) < 2**32 for word in values)):
            raise ValueError(f"Malformed atomic view fixture for {label}")
        if (any(int(v) == 0 for v in values[-3 * LANES:-2 * LANES] + values[-LANES:])
                or any(int(v) for v in values[-2 * LANES:-LANES])):
            raise ValueError(f"Incorrect view gradient or missing control at {label}")
        cases.append((name, run, ",".join(values[inputs:])))
    if len(cases) != 58:
        raise ValueError("Changed view program count")
    return cases


def verify(path, required, backends, *, cases=None):
    """Check the program-major stream, every result word, adapter order and final marker."""
    expected = [",".join(row) for row in (reference() if cases is None else cases)]
    return VERIFY(path, required, backends, "atomic view", "PARALLIX_ATOMIC_VIEW",
                  "Atomic view checks passed", expected)


def attach(signatures, evidence):
    """Only count the explicit reverse path for signatures with the matching view family."""
    seen = set()
    for label, family, group, rank, op, ordinal, _ in programs():
        key = ("kernel", "warp." + op, ordinal)
        item = evidence.get(key)
        types = signatures.get(key, ("", ""))[1]
        index = group if rank == 1 else "warp._src.types.Int"
        prefix = f"arr={family}(ndim=1, dtype=Any), i={index}, "
        if (not types.startswith(prefix) or types.count("=") != rank + 4 or key in seen
                or not item or item[0] == "unverified" or item[2] != "unverified"):
            raise ValueError(f"Changed atomic view registration {label}")
        seen.add(key)
        sample = f"sampled atomic-view.{label}"
        item[0] += f" | {sample} (16 uncontended old values and full f32 storage)"
        item[2] = f"{sample} (Warp CPU explicit adjoint, 37 isolated and 37 mixed gradients, no Tape)"

