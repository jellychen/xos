"""Run or independently verify Parallix typed rigid expressions against Warp 1.20.1 CPU."""

import argparse
import os
from pathlib import Path
import runpy
import subprocess
import sys
from tempfile import TemporaryDirectory

HERE = Path(__file__).resolve().parent
AUDIT = runpy.run_path(str(HERE / "audit.py"))
LAYOUT = AUDIT["RIGID"]
TARGET = "parallix_rigid_precision"


def check(paths, require, lanes, seed):
    """Keep large-run completion counters separate from raw fixed regression evidence."""
    devices = set()
    words = sum(output + gradients for _, output, gradients, _ in LAYOUT["reference"]()) * lanes
    raw = (lanes, seed) == (LAYOUT["FIXED"], LAYOUT["SEED"])
    for path in paths:
        observed = LAYOUT["verify"](path, (), AUDIT["BACKENDS"], lanes=lanes, seed=seed)
        for name, index in observed:
            devices.add(name)
            print(f"{path.name} {name}[{index}] 0/{words} unequal ({'raw words' if raw else 'counters'})")
    missing = set(require) - devices
    if missing:
        raise ValueError(f"Missing rigid adapters {sorted(missing)}")


def main():
    """Build and execute with an isolated temporary directory or check existing logs."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--mode", choices=("cpu", "all"), default="cpu")
    parser.add_argument("--lanes", type=int, default=LAYOUT["FIXED"])
    parser.add_argument("--seed", type=int, default=LAYOUT["SEED"])
    parser.add_argument("--check", nargs="+", type=Path, help="Audit complete logs without building")
    parser.add_argument("--require", action="append", default=[], choices=sorted(AUDIT["BACKENDS"]))
    parser.add_argument("config", nargs=argparse.REMAINDER, help="Build flags following --")
    args = parser.parse_args()
    if not 20 <= args.lanes <= 65536 or not 0 <= args.seed < 2**32:
        parser.error("Use 20..65536 lanes and a uint32 seed")
    if args.check:
        if args.config:
            parser.error("Build options do not apply to log checks")
        try:
            check(args.check, args.require, args.lanes, args.seed)
        except (OSError, ValueError) as error:
            parser.error(str(error))
        return 0
    if args.require:
        parser.error("Use --require when checking logs with --check")
    parent = os.environ.get("NXR_TEST_RUN_DIR")
    options = ["--lanes", str(args.lanes), "--seed", str(args.seed)]
    if not parent:
        flags = args.config[1:] if args.config[:1] == ["--"] else args.config
        return subprocess.call([sys.executable, "-I", HERE.parent / "run-clean.py", "--parallix_only=y",
                                *flags, "--", sys.executable, "-I", Path(__file__).resolve(),
                                "--mode", args.mode, *options])
    with TemporaryDirectory(dir=parent) as tmp:
        root = Path(tmp)
        sample = root / "rigid.txt"
        mapping = root / "registrations.csv"
        os.environ.setdefault("WARP_CACHE_PATH", str(root / "warp"))
        subprocess.run([sys.executable, "-I", HERE / "rigid-precision-reference.py",
                        "--output", sample, "--manifest", mapping, *options], check=True)
        LAYOUT["manifest"]()
        if mapping.read_bytes() != (HERE / "rigid-precision-samples.csv").read_bytes():
            raise ValueError("Warp selected different rigid registrations")
        if (args.lanes, args.seed) == (LAYOUT["FIXED"], LAYOUT["SEED"]):
            LAYOUT["reference"]()
            if sample.read_bytes() != (HERE / "rigid-precision-reference.txt").read_bytes():
                raise ValueError("Unexpected Warp rigid inputs, results or gradients")
        subprocess.run(["xmake", "build", TARGET], check=True)
        return subprocess.call(["xmake", "run", TARGET, sample, args.mode])


if __name__ == "__main__":
    raise SystemExit(main())
