"""Compare every Unicode scalar and check both directions of single-solid STEP transfer."""

import argparse
import hashlib
import json
from pathlib import Path
import subprocess


def run(path, data, *args):
    return subprocess.run([path, *args], input=data, stdout=subprocess.PIPE, check=True).stdout


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("native", "rust", "out"):
        parser.add_argument("--" + name, type=Path, required=True)
    parser.add_argument("--replay", type=Path, action="append", default=[])
    args = parser.parse_args()
    text = "".join(chr(i) for i in range(0x110000) if not 0xd800 <= i <= 0xdfff)
    data = text.encode()
    literal = run(args.rust, data, "--labels")
    local = run(args.native, b"", "--write")
    returned = run(args.rust, local)
    for path in [args.native, *args.replay]:
        if run(path, data, "--labels") != literal:
            raise ValueError(f"STEP string mismatch with {path}")
        if path != args.native and run(path, b"", "--write") != local:
            raise ValueError(f"STEP output mismatch with {path}")
        run(path, returned, "--read")
    report = dict(scalars=len(text), bodies=256, replays=len(args.replay),
                  literal_sha256=hashlib.sha256(literal).hexdigest(),
                  native_sha256=hashlib.sha256(local).hexdigest(),
                  rust_sha256=hashlib.sha256(returned).hexdigest())
    result = json.dumps(report, sort_keys=True, indent=2)
    print(result)
    args.out.write_text(result + "\n")


if __name__ == "__main__":
    main()
