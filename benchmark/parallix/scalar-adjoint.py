"""Replay scalar values and input derivatives against a fresh Warp 1.20.1 CPU run."""

import argparse
import os
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory

HERE = Path(__file__).resolve().parent
TARGET = "parallix_scalar_adjoint"


def main():
    """Use one clean build for the math policy test and selected device comparisons."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--mode", choices=("host", "cpu", "all"), default="host",
                        help="Native CPU family, portable CPU alone or portable on all general devices")
    parser.add_argument("--generic", action="store_true",
                        help="Select shadowed Warp scalar registrations and log each actual resolution")
    parser.add_argument("--lanes", type=int, default=4097)
    parser.add_argument("--seed", type=int, default=735219)
    parser.add_argument("config", nargs=argparse.REMAINDER, help="xmake options after --")
    special = parser.add_mutually_exclusive_group()
    special.add_argument("--edges", action="store_true",
                         help="Run a separate 4097-row fixture spanning all binary32 exponents")
    special.add_argument("--polar", action="store_true",
                         help="Probe subnormal ratio midpoints, their neighbors and all quadrants")
    args = parser.parse_args()
    if (args.edges or args.polar) and (args.lanes, args.seed) != (4097, 735219):
        parser.error("Use --edges or --polar without a custom seed or lane count")
    if not 12 <= args.lanes <= 1_000_000 or not 0 <= args.seed < 2**32:
        parser.error("Expected 12..1000000 lanes and a u32 seed")
    options = ["--lanes", str(args.lanes), "--seed", str(args.seed)]
    if args.edges:
        options = ["--edges"]
    elif args.polar:
        options = ["--polar"]
    if args.generic:
        options.append("--generic")
    parent = os.environ.get("NXR_TEST_RUN_DIR")
    if not parent:
        flags = args.config[1:] if args.config[:1] == ["--"] else args.config
        return subprocess.call([sys.executable, "-I", HERE.parent / "run-clean.py", "--parallix_only=y",
                                *flags, "--", sys.executable, "-I", Path(__file__).resolve(),
                                "--mode", args.mode, *options])
    with TemporaryDirectory(dir=parent) as temp:
        path = Path(temp) / "scalar.bin"
        os.environ.setdefault("WARP_CACHE_PATH", str(Path(temp) / "warp"))
        subprocess.run([sys.executable, "-I", HERE / "scalar-adjoint-reference.py", path, *options], check=True)
        subprocess.run(["xmake", "build", TARGET], check=True)
        subprocess.run(["xmake", "run", TARGET, "policy"], check=True)
        return subprocess.call(["xmake", "run", TARGET, path, args.mode])


if __name__ == "__main__":
    raise SystemExit(main())
