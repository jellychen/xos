"""Check all typed matrix factorization programs and gradients against Warp CPU."""

import argparse
import os
from pathlib import Path
import runpy
import subprocess
import sys
from tempfile import TemporaryDirectory

HERE = Path(__file__).resolve().parent
LAYOUT = runpy.run_path(str(HERE / "factor-layout.py"))
BACKENDS = runpy.run_path(str(HERE / "audit.py"))["BACKENDS"]
TARGET = "parallix_factor"


def check_polar(path, devices):
    """Require exactly one successful million-lane comparison for each factor device."""
    records = []
    for line in path.read_text(encoding="utf-8").splitlines():
        if line.startswith(("Polar mismatch", "Polar comparison failed", "Traceback (most recent call last)")):
            raise ValueError("Failed polar run")
        if line.startswith(("PARALLIX_POLAR", "Polar checks passed")):
            records.append(line)
    expected = [f"PARALLIX_POLAR,{name},{index},1000000,3290129123,18000000,0,0"
                for name, index in devices]
    if records != expected + ["Polar checks passed"]:
        raise ValueError("Incomplete polar results, different device order or unequal words")


def check(root, stress, require, polar):
    """Keep device order and all concrete and generic signatures identical across batches."""
    devices = LAYOUT["verify"](root / "fixed.log", (), BACKENDS)
    missing = set(require) - {name for name, _ in devices}
    if missing:
        raise ValueError(f"Missing factor targets {sorted(missing)}")
    if stress and LAYOUT["verify"](root / "stress.log", devices, BACKENDS, True) != devices:
        raise ValueError("Changed factor roster")
    for batch in (["fixed", "stress"] if stress else ["fixed"]):
        lines = (root / (batch + ".log")).read_text(encoding="utf-8").splitlines()
        zeros = [line for line in lines if line.startswith("Structural zeros ")]
        if zeros != [f"Structural zeros {name}[{index}] 524288 words passed" for name, index in devices]:
            raise ValueError("Incomplete structural zero checks")
    if polar:
        check_polar(root / "polar.log", devices)
        print(f"Polar checks passed, {len(devices)} devices with 18000000 words each")
    for name, index in devices:
        print(f"{name}[{index}] all 20 factor checks passed")


def run(args, tmp):
    """Generate each independent Warp reference and run it on every requested backend."""
    root = args.output
    root.mkdir(parents=True, exist_ok=True)
    if any(root.iterdir()):
        raise ValueError("Use an empty factor report directory")
    subprocess.run(["xmake", "build", TARGET], check=True)
    env = dict(os.environ, WARP_CACHE_PATH=str(tmp / "warp"))
    for large in ([False, True] if args.stress else [False]):
        tail = "-stress.log" if large else ".log"
        fixture = tmp / "factors.txt"
        command = [sys.executable, "-I", HERE / "factor-reference.py", "--output", fixture]
        if large:
            command.append("--stress")
        with (root / ("warp" + tail)).open("x", encoding="utf-8") as stream:
            subprocess.run(command, stdout=stream, stderr=subprocess.STDOUT, env=env, check=True)
        with (root / ("stress.log" if large else "fixed.log")).open("x", encoding="utf-8") as stream:
            subprocess.run(["xmake", "run", TARGET, args.mode, fixture],
                           stdout=stream, stderr=subprocess.STDOUT, check=True)
    if args.polar:
        subprocess.run(["xmake", "build", "parallix_polar"], check=True)
        fixture = tmp / "polar.bin"
        with (root / "warp-polar.log").open("x", encoding="utf-8") as stream:
            command = [sys.executable, "-I", HERE / "polar-reference.py", "--output", fixture]
            subprocess.run(command, stdout=stream, stderr=subprocess.STDOUT, env=env, check=True)
        with (root / "polar.log").open("x", encoding="utf-8") as stream:
            subprocess.run(["xmake", "run", "parallix_polar", args.mode, fixture],
                           stdout=stream, stderr=subprocess.STDOUT, check=True)
    check(root, args.stress, args.require, args.polar)


def main():
    """Build in a transient workspace or recheck the reports without loading Warp."""
    parser = argparse.ArgumentParser(description=__doc__)
    io = parser.add_mutually_exclusive_group(required=True)
    io.add_argument("--output", type=Path, help="New or empty report directory")
    io.add_argument("--check", type=Path, help="Verify saved logs")
    parser.add_argument("--mode", choices=("cpu", "all"), default="cpu")
    parser.add_argument("--stress", action="store_true")
    parser.add_argument("--polar", action="store_true", help="Add one million stretch tensors and gradients")
    parser.add_argument("--require", action="append", choices=sorted(BACKENDS), default=[])
    parser.add_argument("config", nargs=argparse.REMAINDER, help="Build options after --")
    args = parser.parse_args()
    try:
        if args.check:
            if args.config:
                parser.error("Build options do not apply to saved reports")
            check(args.check, args.stress, args.require, args.polar)
            return 0
        parent = os.environ.get("NXR_TEST_RUN_DIR")
        if not parent:
            flags = args.config[1:] if args.config[:1] == ["--"] else args.config
            options = ["--output", str(args.output.resolve()), "--mode", args.mode]
            if args.stress:
                options.append("--stress")
            if args.polar:
                options.append("--polar")
            for name in args.require:
                options.extend(["--require", name])
            return subprocess.call([sys.executable, "-I", HERE.parent / "run-clean.py", "--parallix_only=y",
                                    *flags, "--", sys.executable, "-I", Path(__file__).resolve(), *options])
        with TemporaryDirectory(dir=parent) as tmp:
            run(args, Path(tmp))
    except (OSError, ValueError) as error:
        parser.error(str(error))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
