"""Check spatial iterators against Warp CPU."""

import argparse
from hashlib import sha256
import os
from pathlib import Path
import runpy
import subprocess
import sys
from tempfile import TemporaryDirectory

HERE = Path(__file__).resolve().parent
LAYOUT = runpy.run_path(str(HERE / "cursor-layout.py"))
BACKENDS = runpy.run_path(str(HERE / "audit.py"))["BACKENDS"]
TARGET = "parallix_cursor"


def check(root, stress, require, *, legacy=False, resident=False, refit=False):
    """Require exact fixed results followed by the same ordered devices under stress."""
    LAYOUT["manifest"]()
    options = dict(legacy=legacy, resident=resident, refit=refit)
    devices = LAYOUT["verify"](root / "fixed.log", (), BACKENDS, **options)
    missing = set(require) - {name for name, _ in devices}
    if missing:
        raise ValueError(f"Missing cursor targets {sorted(missing)}")
    if stress and LAYOUT["verify"](root / "stress.log", devices, BACKENDS, stress=True, **options) != devices:
        raise ValueError("Changed cursor device order")
    modes = LAYOUT["RESIDENT"] if resident or refit else LAYOUT["MODES"]
    count = len(LAYOUT["KINDS"]) * (2 if legacy else len(modes))
    for name, index in devices:
        print(f"{name}[{index}] all {count} cursor programs passed")


def run(args, tmp):
    """Regenerate and pin both the actual Warp overloads and the raw comparison inputs."""
    root = args.output
    root.mkdir(parents=True, exist_ok=True)
    if any(root.iterdir()):
        raise ValueError("Use an empty cursor report directory")
    subprocess.run(["xmake", "build", TARGET], check=True)
    env = dict(os.environ, WARP_CACHE_PATH=str(tmp / "warp"))
    for batch in (["fixed", "stress"] if args.stress else ["fixed"]):
        fixture = tmp / (batch + ".txt")
        manifest = tmp / (batch + ".csv")
        command = [sys.executable, "-I", HERE / "cursor-reference.py",
                   "--output", fixture, "--manifest", manifest]
        if args.refit:
            command.append("--refit")
        if batch == "stress":
            command.extend(["--lanes", str(LAYOUT["LARGE"]), "--seed", str(LAYOUT["LARGE_SEED"])])
        with (root / f"warp-{batch}.log").open("x", encoding="utf-8") as stream:
            subprocess.run(command, stdout=stream, stderr=subprocess.STDOUT, env=env, check=True)
        if manifest.read_bytes() != (HERE / "cursor-samples.csv").read_bytes():
            raise ValueError("Changed Warp cursor signatures")
        if batch == "stress":
            if sha256(fixture.read_bytes()).hexdigest() != LAYOUT["LARGE_HASH"]:
                raise ValueError("Changed Warp cursor stress results")
        elif fixture.read_bytes() != (HERE / "cursor-reference.txt").read_bytes():
            raise ValueError("Changed Warp cursor reference")
        with (root / (batch + ".log")).open("x", encoding="utf-8") as stream:
            flags = ["refit"] if args.refit else ["resident"] if args.resident else []
            subprocess.run(["xmake", "run", TARGET, args.mode, fixture, *flags],
                           stdout=stream, stderr=subprocess.STDOUT, check=True)
    check(root, args.stress, args.require, resident=args.resident, refit=args.refit)


def main():
    """Build in a transient workspace or recheck the reports without loading Warp."""
    parser = argparse.ArgumentParser(description=__doc__)
    io = parser.add_mutually_exclusive_group(required=True)
    io.add_argument("--output", type=Path, help="New or empty report directory")
    io.add_argument("--check", type=Path, help="Verify saved logs")
    parser.add_argument("--mode", choices=("cpu", "all"), default="cpu")
    parser.add_argument("--stress", action="store_true")
    parser.add_argument("--require", action="append", choices=sorted(BACKENDS), default=[])
    parser.add_argument("config", nargs=argparse.REMAINDER, help="Build options after --")
    parser.add_argument("--legacy", action="store_true", help="Recheck archived direct and named walks only")
    parser.add_argument("--resident", action="store_true", help="Query persistent device hierarchies")
    parser.add_argument("--refit", action="store_true", help="Move geometry on both Warp and Parallix")
    args = parser.parse_args()
    if args.refit and (args.resident or args.legacy):
        parser.error("Use --refit alone to check the updated resident trees")
    if args.legacy and args.resident:
        parser.error("Legacy reports contain no resident queries")
    if args.legacy and not args.check:
        parser.error("--legacy applies only to archived logs")
    try:
        if args.check:
            if args.config:
                parser.error("Build options do not apply to saved reports")
            check(args.check, args.stress, args.require, legacy=args.legacy, resident=args.resident, refit=args.refit)
            return 0
        parent = os.environ.get("NXR_TEST_RUN_DIR")
        if not parent:
            flags = args.config[1:] if args.config[:1] == ["--"] else args.config
            options = ["--output", str(args.output.resolve()), "--mode", args.mode]
            if args.stress:
                options.append("--stress")
            if args.refit:
                options.append("--refit")
            if args.resident:
                options.append("--resident")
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
