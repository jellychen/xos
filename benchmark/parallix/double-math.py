"""Run a clean native binary64 comparison or recheck a saved Parallix log."""

import argparse
import os
from pathlib import Path
import runpy
import subprocess
import sys
from tempfile import TemporaryDirectory

HERE = Path(__file__).resolve().parent
LAYOUT = runpy.run_path(str(HERE / "double-math-layout.py"))
TARGET = "parallix_double_math"


def main():
    """Pin the fixture identity before comparing and keep large files out of the source tree."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--million", action="store_true", help="Use one million rows with a different seed")
    parser.add_argument("--check", type=Path, help="Verify a completed log with the standard library")
    parser.add_argument("--require", action="append", choices=LAYOUT["HOSTS"], default=[])
    parser.add_argument("config", nargs=argparse.REMAINDER, help="xmake options after --")
    args = parser.parse_args()
    lanes, seed = (1_000_000, 2797060021) if args.million else (LAYOUT["LANES"], LAYOUT["SEED"])
    if args.check:
        try:
            devices = LAYOUT["verify"](args.check, [(name, 0) for name in args.require],
                                       lanes=lanes, seed=seed)
        except (ValueError, OSError) as error:
            parser.error(str(error))
        for name, index in sorted(devices):
            print(f"{name}[{index}] Warp CPU 0/{lanes * len(LAYOUT['NAMES']) * 3} unequal binary64 results")
        return 0
    if args.require:
        parser.error("--require needs --check")
    parent = os.environ.get("NXR_TEST_RUN_DIR")
    if not parent:
        flags = args.config[1:] if args.config[:1] == ["--"] else args.config
        return subprocess.call([sys.executable, "-I", HERE.parent / "run-clean.py", "--parallix_only=y",
                                *flags, "--", sys.executable, "-I", Path(__file__).resolve(),
                                *(["--million"] if args.million else [])])
    with TemporaryDirectory(dir=parent) as temp:
        fixture = Path(temp) / "double.bin"
        os.environ.setdefault("WARP_CACHE_PATH", str(Path(temp) / "warp"))
        subprocess.run([sys.executable, "-I", HERE / "double-math-reference.py", fixture,
                        "--lanes", str(lanes), "--seed", str(seed)], check=True)
        subprocess.run(["xmake", "build", TARGET], check=True)
        return subprocess.call(["xmake", "run", TARGET, fixture])


if __name__ == "__main__":
    raise SystemExit(main())
