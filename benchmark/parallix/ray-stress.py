"""Build once and compare all 39 fields using fresh Warp CPU ray references."""

import argparse
import os
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory

HERE = Path(__file__).resolve().parent
CASES = {
    "fixed": (4097, 347921),
    "million": (1000000, 347921),
    "edges": (65536, 0),
}


def main():
    """Keep binary fixtures in the clean test workspace and verify them before launch."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--all", action="store_true", help="Replay on every available general adapter")
    parser.add_argument("--case", choices=CASES, default="million")
    parser.add_argument("config", nargs=argparse.REMAINDER, help="xmake options after --")
    args = parser.parse_args()
    parent = os.environ.get("NXR_TEST_RUN_DIR")
    if not parent:
        options = args.config[1:] if args.config[:1] == ["--"] else args.config
        command = [sys.executable, "-I", HERE.parent / "run-clean.py", "--parallix_only=y", *options,
                   "--", sys.executable, "-I", Path(__file__).resolve(), "--case", args.case]
        return subprocess.call(command + (["--all"] if args.all else []))
    with TemporaryDirectory(dir=parent) as temp:
        path = Path(temp) / "rays.bin"
        os.environ.setdefault("WARP_CACHE_PATH", str(Path(temp) / "warp"))
        count, seed = CASES[args.case]
        generate = [sys.executable, "-I", HERE / "ray-reference.py", path,
                    "--lanes", str(count), "--seed", str(seed)]
        if args.case == "edges":
            generate.append("--edges")
        subprocess.run(generate, check=True)
        subprocess.run(["xmake", "build", "parallix_ray_stress"], check=True)
        subprocess.run(["xmake", "run", "parallix_ray_stress", path, "all" if args.all else "cpu"], check=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
