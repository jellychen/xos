"""Compare every typed matrix, vector and spatial output and input adjoint against Warp CPU."""

import argparse
import hashlib
import os
from pathlib import Path
import runpy
import struct
import subprocess
import sys
from tempfile import TemporaryDirectory

import numpy as np
import warp as wp


HERE = Path(__file__).resolve().parent


def generate(path, lanes, seed):
    """Write a bounded set of labelled blocks with exact raw operands and oracle responses."""
    oracle = runpy.run_path(str(HERE / "shaped-reference.py"))
    half = runpy.run_path(str(HERE / "matrix-half-layout.py"))
    shaped = oracle["layout"]
    widths = dict(half["shapes"]()) | dict(shaped["shapes"]())

    def cases():
        for item in half["programs"]():
            yield (*item, "float16")
        yield from shaped["programs"]()

    digest = hashlib.sha256()
    with path.open("wb") as file:
        def write(data):
            digest.update(data)
            file.write(data)

        def append(label, words):
            stride, forward, gradients = widths[label]
            tag = label.encode("ascii")
            write(struct.pack("<4I", len(tag), stride, forward, gradients))
            write(tag)
            raw = np.ascontiguousarray(words, dtype="<u4")
            write(raw[:, :stride].tobytes())
            write(raw[:, stride:].tobytes())

        write(struct.pack("<8s3I", b"WP1201S1", seed, lanes, len(widths)))
        oracle["generate"](file, cases, widths.items, seed, lanes=lanes, append=append)

    print(f"PARALLIX_FIXTURE,{path.stat().st_size},{digest.hexdigest()}")
    print(f"Warp {wp.__version__} seed {seed}, {len(widths)} programs, {lanes} lanes, "
          f"{lanes * sum(x[1] + x[2] for x in widths.values())} words", flush=True)


def main():
    """Build and run the same graphs used in the ordinary 37-lane suite."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--lanes", type=int, default=4097)
    parser.add_argument("--seed", type=int, default=1257407927)
    parser.add_argument("--all", action="store_true", help="Compare every available general adapter")
    parser.add_argument("config", nargs=argparse.REMAINDER, help="xmake options after --")
    args = parser.parse_args()
    if wp.__version__ != "1.20.1" or sys.byteorder != "little":
        parser.error("Use warp-lang 1.20.1 on a little-endian test host")
    if not 8 <= args.lanes <= 16384 or not 0 <= args.seed < 2**32:
        parser.error("Use 8 to 16384 lanes and a uint32 seed")
    parent = os.environ.get("NXR_TEST_RUN_DIR")
    if not parent:
        options = args.config[1:] if args.config[:1] == ["--"] else args.config
        command = [sys.executable, "-I", HERE.parent / "run-clean.py", "--parallix_only=y", *options,
                   "--", sys.executable, "-I", Path(__file__).resolve(),
                   "--lanes", str(args.lanes), "--seed", str(args.seed)]
        return subprocess.call(command + (["--all"] if args.all else []))
    with TemporaryDirectory(dir=parent) as directory:
        path = Path(directory) / "shaped.bin"
        os.environ.setdefault("WARP_CACHE_PATH", str(Path(directory) / "warp"))
        with wp.ScopedDevice("cpu"):
            generate(path, args.lanes, args.seed)
        subprocess.run(["xmake", "build", "parallix_shaped_stress"], check=True)
        subprocess.run(["xmake", "run", "parallix_shaped_stress", path,
                        "all" if args.all else "cpu"], check=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
