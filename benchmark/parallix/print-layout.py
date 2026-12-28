"""Audit resident Warp print replay and cotangent snapshots byte for byte."""

from functools import cache
from hashlib import sha256
from pathlib import Path
import runpy

HERE = Path(__file__).resolve().parent
VERIFY = runpy.run_path(str(HERE / "program-trace.py"))["verify_programs"]


@cache
def reference():
    """Pin both the chronological transcript and the underlying array encodings."""
    data = (HERE / "print-reference.txt").read_bytes().replace(b"\r\n", b"\n")
    if sha256(data).hexdigest() != "4551927c2cef034e0eef8dc45b4544f74d6da9042ce4061455ae16bc1b6e0289":
        raise ValueError("Changed Warp print fixture")
    rows = []
    for seed, line in zip((2, -3, 0), data.splitlines(), strict=True):
        fields = list(map(int, line.split()))
        text = bytes(fields[14:])
        if (fields[0] != seed or len(text) != fields[13] or text.count(b"adj: ") != 15
                or not text.endswith(b"adj: first\n")):
            raise ValueError("Unexpected Warp print transcript")
        rows.append(",".join(map(str, fields)))
    return rows


def verify(path, required, backends):
    """Require all seeds, output bytes, gradients and the final success marker."""
    return VERIFY(path, required, backends, "print", "PARALLIX_PRINT", "Print checks passed", reference())


def attach(signatures, evidence, bits):
    """Count the single generic print registration only after checking actual reverse output."""
    key = ("kernel", "warp.print", 0)
    if signatures.get(key) != ("(value)", "value=Any"):
        raise ValueError("Changed Warp print signature")
    item = evidence[key]
    if not item[0].startswith("sampled diagnostic.bytes ") or item[2] != "unverified":
        raise ValueError("Unexpected Warp print evidence")
    item[0] += " | sampled print.tape (forward and replay, two launches)"
    item[2] = "sampled print.tape (3 weights, 45 adjoint lines, 9 leaf gradient words)"
    item[3] = bits
