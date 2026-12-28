"""Regenerate shaped inputs with Warp and check all primal and adjoint words on selected devices."""

import argparse
import os
from pathlib import Path
import runpy
import subprocess
import sys
from tempfile import TemporaryDirectory

HERE = Path(__file__).resolve().parent
AUDIT = runpy.run_path(str(HERE / "audit.py"))
LAYOUT = AUDIT["AGGREGATE"]
BACKENDS = AUDIT["BACKENDS"]


def check(root, stress, require):
    """Require an exact raw trace for the fixed programs and validate any requested stress run."""
    devices = LAYOUT["verify"](root / "aggregate.log", (), BACKENDS)
    missing = set(require) - {name for name, _ in devices}
    if missing:
        raise ValueError(f"Missing devices {sorted(missing)}")
    lanes = LAYOUT["FIXED"]
    if stress:
        if LAYOUT["verify"](root / "stress.log", devices, BACKENDS, stress=True) != devices:
            raise ValueError("Changed device order in aggregate stress report")
        lanes += LAYOUT["STRESS"][0]
    count = sum(sum(LAYOUT["widths"](args, result)[1:]) for _, _, _, args, result in LAYOUT["cases"]())
    for name, index in devices:
        print(f"{name}[{index}] 0/{count * lanes} aggregate words unequal to Warp CPU")


def run(args, tmp):
    """Verify both native selection and every generated word before dispatching a fixture."""
    root = args.output
    root.mkdir(parents=True, exist_ok=True)
    if any(root.iterdir()):
        raise ValueError("Use an empty report directory")
    target = "parallix_aggregate"
    subprocess.run(["xmake", "build", target], check=True)
    for name in (["aggregate", "stress"] if args.stress else ["aggregate"]):
        fixed = name == "aggregate"
        lanes, seed = (LAYOUT["FIXED"], LAYOUT["SEED"]) if fixed else LAYOUT["STRESS"]
        path = tmp / f"{name}.txt"
        manifest = root / f"{name}-samples.csv"
        command = [sys.executable, "-I", HERE / "aggregate-reference.py", "--output", path,
                   "--manifest", manifest, "--lanes", str(lanes), "--seed", str(seed)]
        with (root / f"{name}-warp.log").open("x", encoding="utf-8") as stream:
            env = dict(os.environ, WARP_CACHE_PATH=str(tmp / name))
            subprocess.run(command, env=env, stderr=subprocess.STDOUT, stdout=stream, check=True)
        if LAYOUT["digest"](manifest) != LAYOUT["MANIFEST"]:
            raise ValueError("Unexpected Warp overload selection")
        if LAYOUT["digest"](path) != LAYOUT["FIXTURE" if fixed else "STRESS_FIXTURE"]:
            raise ValueError("Unexpected Warp input or output words")
        with (root / f"{name}.log").open("x", encoding="utf-8") as stream:
            subprocess.run(["xmake", "run", target, args.mode, path], stdout=stream,
                           stderr=subprocess.STDOUT, check=True)
    check(root, args.stress, args.require)


def main():
    """Keep all build products and temporary Warp caches in a clean test directory."""
    parser = argparse.ArgumentParser(description=__doc__)
    io = parser.add_mutually_exclusive_group(required=True)
    io.add_argument("--output", type=Path, help="Generate a fresh report in an empty directory")
    io.add_argument("--check", type=Path, help="Recheck report files without Warp or xmake")
    parser.add_argument("--mode", choices=("cpu", "all"), default="cpu")
    parser.add_argument("--stress", action="store_true", help="Also compare 4097 independently seeded rows")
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
