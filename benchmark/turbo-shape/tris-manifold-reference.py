"""Compare original face rows and canonical corner partitions against isolated libigl runs."""

import argparse
import hashlib
import json
from pathlib import Path
import struct
import subprocess
import tempfile


def digest(inputs, outputs):
    """Hash shape references and vertex equivalence independently of vertex numbering."""
    shape = hashlib.sha256()
    partition = hashlib.sha256()
    count = 0
    corners = 0
    with inputs.open("rb") as source, outputs.open("rb") as result:
        for original, row in zip(source, result, strict=True):
            face_count, *indices = map(int, original.split())
            status, size, _, *labels = row.split()
            if int(status) != 1 or len(labels) != len(indices) or len(labels) != face_count * 3:
                raise ValueError(f"Invalid coverage at case {count}")
            rank = {}
            canonical = [rank.setdefault(label, len(rank)) for label in labels]
            if len(rank) != int(size):
                raise ValueError(f"Unexpected isolated output at case {count}")
            shape.update(struct.pack(f"<{len(indices) + 1}I", face_count, *indices))
            partition.update(struct.pack(f"<{len(canonical) + 1}I", len(rank), *canonical))
            count += 1
            corners += len(indices)
    return {
        "cases": count,
        "retained_corners": corners,
        "source_sha256": shape.hexdigest(),
        "partition_sha256": partition.hexdigest(),
    }


def main():
    """Run the in-tree generators and compare to immutable independent solver fingerprints."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("regular", type=Path)
    parser.add_argument("combined", type=Path)
    args = parser.parse_args()
    reference = json.loads(Path(__file__).with_suffix(".json").read_text())
    for name, program in vars(args).items():
        expected = reference[name]
        with tempfile.TemporaryDirectory() as tmp:
            source, result = Path(tmp) / "input", Path(tmp) / "result"
            subprocess.run([program.resolve(), str(expected["cases"]), source, result], check=True)
            actual = digest(source, result)
            if actual != expected:
                raise SystemExit(f"{name} mismatch {actual}")
            print(f'{name} matched {actual["cases"]} cases and {actual["retained_corners"]} corners')


if __name__ == "__main__":
    main()
