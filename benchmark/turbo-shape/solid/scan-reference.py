"""Extract only the independent Open3D compressed fixture from the pinned upstream tests."""

import argparse
from pathlib import Path
import re
import subprocess


def main():
    args = argparse.ArgumentParser(description=__doc__)
    args.add_argument("pcd", type=Path, help="SolidCraft crates/io/src/pcd.rs")
    args.add_argument("out", type=Path, help="New output .pcd path")
    paths = args.parse_args()
    blob = subprocess.check_output(["git", "hash-object", paths.pcd], text=True).strip()
    if blob != "11c946f53672c92b95c9b5d62d2d7dc7fd21e232":
        raise ValueError("Check updated sample source before changing revisions")
    text = paths.pcd.read_text(encoding="utf-8")
    block = text.split("const COMPRESSED_BY_OPEN3D:", 1)[1].split("];", 1)[0]
    payload = bytes(int(n, 16) for n in re.findall(r"0x([0-9a-fA-F]{2})", block))
    if len(payload) != 96:
        raise ValueError("Unexpected Open3D block length")
    with paths.out.open("xb") as output:
        output.write(b"VERSION 0.7\nFIELDS x y z rgb\nSIZE 4 4 4 4\nTYPE F F F U\n"
                     b"COUNT 1 1 1 1\nWIDTH 16\nHEIGHT 1\nPOINTS 16\nDATA binary_compressed\n")
        output.write(payload)


if __name__ == "__main__":
    main()
