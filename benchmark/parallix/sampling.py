"""Run the three Warp CPU volume and texture comparisons in one clean build."""

import argparse
import os
from pathlib import Path
import runpy
import subprocess
import sys
from tempfile import TemporaryDirectory

HERE = Path(__file__).resolve().parent
AUDIT = runpy.run_path(str(HERE / "audit.py"))
BACKENDS = AUDIT["BACKENDS"]
SUITES = {"volume-affine": AUDIT["AFFINE"], "volume-sampling": AUDIT["SAMPLING"],
          "texture-adjoint": AUDIT["TEXTURE"]}


def check(root, stress, require):
    """Require the same complete set of adapters for every requested program and batch."""
    devices = ()
    total = 0
    for suite, layout in SUITES.items():
        for large in ([False, True] if stress else [False]):
            name = suite + ("-stress" if large else "")
            current = layout["verify"](root / f"{name}.log", devices, BACKENDS, stress=large)
            if devices and current != devices:
                raise ValueError(f"Changed device order in {name}")
            devices = current
            total += sum(int(row.split(",", 5)[4]) for row in layout["reference"](large))
    missing = set(require) - {name for name, _ in devices}
    if missing:
        raise ValueError(f"Missing devices {sorted(missing)}")
    for name, index in devices:
        print(f"{name}[{index}] 0/{total} volume and texture words unequal to Warp CPU")


def run(args, tmp):
    """Check independent Warp reference hashes before running each native comparison."""
    root = args.output
    root.mkdir(parents=True, exist_ok=True)
    if any(root.iterdir()):
        raise ValueError("Use an empty report directory")
    for suite in SUITES:
        target = "parallix_" + suite.replace("-", "_")
        subprocess.run(["xmake", "build", target], check=True)
        for large in ([False, True] if args.stress else [False]):
            name = suite + ("-stress" if large else "")
            path = tmp / f"{name}.txt"
            command = [sys.executable, "-I", HERE / f"{suite}-reference.py", "--output", path]
            if large:
                command.append("--stress")
            with (root / f"{name}-warp.log").open("x", encoding="utf-8") as stream:
                env = dict(os.environ, WARP_CACHE_PATH=str(tmp / "cache"))
                subprocess.run(command, env=env, stderr=subprocess.STDOUT, stdout=stream, check=True)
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
