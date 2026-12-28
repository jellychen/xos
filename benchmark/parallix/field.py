"""Generate and recheck Warp random streams, angular samples and Perlin gradients."""

import argparse
import os
from pathlib import Path
import runpy
import subprocess
import sys
from tempfile import TemporaryDirectory

HERE = Path(__file__).resolve().parent
AUDIT = runpy.run_path(str(HERE / "audit.py"))
LAYOUT = AUDIT["FIELDS"]
BACKENDS = AUDIT["BACKENDS"]


def check(root, stress, require):
    """Revalidate both mathematical policies, the device lists and all raw words."""
    roster = LAYOUT["verify"](root / "field.log", (), BACKENDS)
    missing = set(require) - {name for name, _ in roster}
    if missing:
        raise ValueError(f"Missing adapters {sorted(missing)}")
    lanes = LAYOUT["LANES"]
    diff = int(LAYOUT["reference"]()["angular.portable"].split(",", 5)[4])
    if stress:
        path = root / "stress.log"
        cases = LAYOUT["stress_reference"](path, (root / "stress.bin").read_bytes())
        if LAYOUT["verify"](path, roster, BACKENDS, cases=cases) != roster:
            raise ValueError("Changed field stress adapter roster")
        lanes += LAYOUT["STRESS"][0]
        diff += int(cases["angular.portable"].split(",", 5)[4])
    for name, index in roster:
        host = f", angular WARP_CPU vs Warp 0/{lanes * 24}" if name in LAYOUT["HOSTS"] else ""
        print(f"{name}[{index}] stream and fields vs Warp 0/{lanes * 95}{host}, "
              f"angular portable vs Warp {diff}/{lanes * 24}, portable vs CPU 0/{lanes * 119} unequal")


def run(args, tmp):
    """Build once and regenerate each reference using an isolated Warp compiler cache."""
    root = args.output
    root.mkdir(parents=True, exist_ok=True)
    if any(root.iterdir()):
        raise ValueError("Use an empty report directory")
    target = "parallix_field"
    subprocess.run(["xmake", "build", target], check=True)
    for name in (["field", "stress"] if args.stress else ["field"]):
        fixed = name == "field"
        lanes, seed = (LAYOUT["LANES"], LAYOUT["SEED"]) if fixed else LAYOUT["STRESS"]
        path = (tmp if fixed else root) / f"{name}.bin"
        command = [sys.executable, "-I", HERE / "field-reference.py", path,
                   "--lanes", str(lanes), "--seed", str(seed)]
        with (root / f"{name}-warp.log").open("x", encoding="utf-8") as stream:
            env = dict(os.environ, WARP_CACHE_PATH=str(tmp / name))
            subprocess.run(command, env=env, stdout=stream, check=True)
        LAYOUT["validate"](path.read_bytes(), lanes, seed)
        with (root / f"{name}.log").open("x", encoding="utf-8") as stream:
            flags = [] if fixed else ["flat"]
            subprocess.run(["xmake", "run", target, args.mode, path, *flags], stdout=stream, check=True)
    check(root, args.stress, args.require)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    io = parser.add_mutually_exclusive_group(required=True)
    io.add_argument("--output", type=Path, help="Generate a fresh report in an empty directory")
    io.add_argument("--check", type=Path, help="Recheck report files without Warp or xmake")
    parser.add_argument("--mode", choices=("cpu", "all"), default="cpu")
    parser.add_argument("--stress", action="store_true", help="Also check 8193 lanes with flat position operands")
    parser.add_argument("--require", action="append", choices=sorted(BACKENDS), default=[])
    parser.add_argument("config", nargs=argparse.REMAINDER, help="Build options after --")
    args = parser.parse_args()
    try:
        if args.check:
            if args.config:
                parser.error("Build options do not apply to saved reports")
            check(args.check, args.stress, args.require)
            return 0
        parent = os.environ.get("NXR_TEST_RUN_DIR")
        if not parent:
            flags = args.config[1:] if args.config[:1] == ["--"] else args.config
            options = ["--output", str(args.output.resolve()), "--mode", args.mode]
            if args.stress:
                options.append("--stress")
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

