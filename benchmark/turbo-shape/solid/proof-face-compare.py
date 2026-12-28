"""Check ordered certainty results and binary64 error bounds for sampled offsets."""

import argparse
from collections import Counter
import hashlib
import json
from pathlib import Path
import subprocess


REFERENCE = "33d96a7067b5847e8b7bc2ccfd248b58335278de29d84b2dba7e40a0f58288fd"


def compare(reference, local):
    """Run all selections and reject missing, reordered or numerically changed outcomes."""
    cases = [(i, which) for i in range(301) for which in range(5)]
    queries = "".join(f"{i} {which}\n" for i, which in cases).encode()
    subprocess.run([local, "--self-test"], check=True)
    if reference.suffix == ".txt":
        original = reference.read_bytes()
    else:
        original = subprocess.check_output([reference], input=queries)
    if hashlib.sha256(original).hexdigest() != REFERENCE:
        raise ValueError("unexpected SolidCore proof capture")
    native = subprocess.check_output([local], input=queries)
    counts = Counter()
    rows = zip(cases, original.splitlines(), native.splitlines(), strict=True)
    for key, expected, actual in rows:
        if actual != expected:
            raise ValueError(f"{key} expected {expected!r}, received {actual!r}")
        values = list(map(int, actual.split()))
        if tuple(values[:2]) != key or len(values) != 3 + 3 * values[2]:
            raise ValueError(f"invalid proof record {key}")
        counts.update(values[4::3])
    if counts != {0: 1086, 1: 404, 2: 1510} or original != native:
        raise ValueError("missing proof coverage or capture mismatch")
    return {
        "revision": "2e34587e1c246dbce92b509ae07a7022344798c8",
        "fixtures": 301,
        "rows": len(cases),
        "face_results": sum(counts.values()),
        "proved": counts[0],
        "checked": counts[1],
        "unchecked": counts[2],
        "sha256": REFERENCE,
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("reference", type=Path, help="Rust executable or fixed .txt replay")
    parser.add_argument("local", type=Path)
    args = parser.parse_args()
    print(json.dumps(compare(args.reference, args.local), indent=2))


if __name__ == "__main__":
    main()
