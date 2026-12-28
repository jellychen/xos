"""Check segment pullbacks and triangle intersections against Warp CPU."""

import argparse
from hashlib import sha256
import os
from pathlib import Path
import runpy
import subprocess
import sys
from tempfile import TemporaryDirectory

HERE = Path(__file__).resolve().parent
LAYOUT = runpy.run_path(str(HERE / "contact-layout.py"))
BACKENDS = runpy.run_path(str(HERE / "audit.py"))["BACKENDS"]
TARGET = "parallix_contact"


def check(root, batches, require):
    """Require exact fixed results followed by the same ordered devices under stress."""
    LAYOUT["manifest"]()
    devices = LAYOUT["verify"](root / "fixed.log", (), BACKENDS)
    missing = set(require) - {name for name, _ in devices}
    if missing:
        raise ValueError(f"Missing contact targets {sorted(missing)}")
    for batch in batches:
        if LAYOUT["verify"](root / f"{batch}.log", devices, BACKENDS, batch=batch) != devices:
            raise ValueError(f"Changed contact device order for {batch}")
    for name, index in devices:
        print(f"{name}[{index}] all 3 contact programs passed")


def run(args, tmp):
    """Regenerate and pin both the actual Warp overloads and the raw comparison inputs."""
    root = args.output
    root.mkdir(parents=True, exist_ok=True)
    if any(root.iterdir()):
        raise ValueError("Use an empty contact report directory")
    subprocess.run(["xmake", "build", TARGET], check=True)
    env = dict(os.environ, WARP_CACHE_PATH=str(tmp / "warp"))
    for batch in ["fixed", *args.batches]:
        fixture = tmp / (batch + ".txt")
        manifest = tmp / (batch + ".csv")
        command = [sys.executable, "-I", HERE / "contact-reference.py",
                   "--output", fixture, "--manifest", manifest]
        if batch != "fixed":
            lanes, seed, _ = LAYOUT["BATCHES"][batch]
            command.extend(["--lanes", str(lanes), "--seed", str(seed)])
        with (root / f"warp-{batch}.log").open("x", encoding="utf-8") as stream:
            subprocess.run(command, stdout=stream, stderr=subprocess.STDOUT, env=env, check=True)
        if manifest.read_bytes() != (HERE / "contact-samples.csv").read_bytes():
            raise ValueError("Changed Warp contact signatures")
        if batch != "fixed":
            digest = sha256()
            with fixture.open("rb") as source:
                for block in iter(lambda: source.read(1 << 20), b""):
                    digest.update(block)
            if digest.hexdigest() != LAYOUT["BATCHES"][batch][2]:
                raise ValueError(f"Changed Warp contact results for {batch}")
        elif fixture.read_bytes() != (HERE / "contact-reference.txt").read_bytes():
            raise ValueError("Changed Warp contact reference")
        with (root / (batch + ".log")).open("x", encoding="utf-8") as stream:
            subprocess.run(["xmake", "run", TARGET, args.mode, fixture],
                           stdout=stream, stderr=subprocess.STDOUT, check=True)
        fixture.unlink()
    check(root, args.batches, args.require)


def main():
    """Build in a transient workspace or recheck the reports without loading Warp."""
    parser = argparse.ArgumentParser(description=__doc__)
    io = parser.add_mutually_exclusive_group(required=True)
    io.add_argument("--output", type=Path, help="New or empty report directory")
    io.add_argument("--check", type=Path, help="Verify saved logs")
    parser.add_argument("--mode", choices=("cpu", "all"), default="cpu")
    parser.add_argument("--stress", action="store_true", help="Also check 65,537 inputs")
    parser.add_argument("--million", action="store_true", help="Add one million inputs per program")
    parser.add_argument("--require", action="append", choices=sorted(BACKENDS), default=[])
    parser.add_argument("config", nargs=argparse.REMAINDER, help="Build options after --")
    args = parser.parse_args()
    args.batches = [name for name in LAYOUT["BATCHES"] if getattr(args, name)]
    try:
        if args.check:
            if args.config:
                parser.error("Build options do not apply to saved reports")
            check(args.check, args.batches, args.require)
            return 0
        parent = os.environ.get("NXR_TEST_RUN_DIR")
        if not parent:
            flags = args.config[1:] if args.config[:1] == ["--"] else args.config
            options = ["--output", str(args.output.resolve()), "--mode", args.mode]
            options.extend("--" + batch for batch in args.batches)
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
