"""Check Warp CPU rotations and full gradients, and compare portable devices with CPU."""

import argparse
import os
from pathlib import Path
import runpy
import subprocess
import sys
from tempfile import TemporaryDirectory

HERE = Path(__file__).resolve().parent
LAYOUT = runpy.run_path(str(HERE / "rotation-layout.py"))
BACKENDS = runpy.run_path(str(HERE / "audit.py"))["BACKENDS"]
TARGET = "parallix_rotation"


def check(root, stress, require, strict):
    """Keep portable and native logs separate and validate all reported host paths."""
    differences = 0
    portable = hosts = ()
    for large in ([False, True] if stress else [False]):
        tail = "-stress.log" if large else ".log"
        devices = LAYOUT["verify_portable"](root / ("portable" + tail), portable, BACKENDS, large)
        native = LAYOUT["verify"](root / ("host" + tail), devices, large)
        if (hosts and (hosts != native or portable != devices)
                or set(native) != {device for device in devices if device[0] in LAYOUT["HOSTS"]}):
            raise ValueError("Changed rotation host or device roster")
        hosts, portable = native, devices
        for line in (root / ("portable" + tail)).read_text(encoding="utf-8").splitlines():
            if line.startswith("Portable vs Warp,"):
                _, name, values, gradients, total = line.split(",")
                differences += int(values) + int(gradients)
                print(f"{name} portable CPU vs Warp {values} forward and "
                      f"{gradients} gradient differences in {total} words")
    missing = set(require) - {name for name, _ in portable}
    if missing:
        raise ValueError(f"Missing rotation targets {sorted(missing)}")
    if strict and differences:
        raise ValueError(f"Portable results differ from Warp in {differences} words")
    for name, index in portable:
        modes = "portable and host" if (name, index) in hosts else "portable"
        print(f"{name}[{index}] {modes} rotation device checks passed")


def run(args, tmp):
    """Generate each independent Warp reference once and use it in both math modes."""
    root = args.output
    root.mkdir(parents=True, exist_ok=True)
    if any(root.iterdir()):
        raise ValueError("Use an empty rotation report directory")
    subprocess.run(["xmake", "build", TARGET], check=True)
    for large in ([False, True] if args.stress else [False]):
        tail = "-stress.log" if large else ".log"
        fixture = tmp / "angles.txt"
        command = [sys.executable, "-I", HERE / "rotation-reference.py", "--output", fixture]
        if large:
            command.append("--stress")
        with (root / ("warp" + tail)).open("x", encoding="utf-8") as stream:
            env = dict(os.environ, WARP_CACHE_PATH=str(tmp / "warp"))
            subprocess.run(command, stdout=stream, stderr=subprocess.STDOUT, env=env, check=True)
        for label, flags in (("host", ["host"]), ("portable", [])):
            with (root / (label + tail)).open("x", encoding="utf-8") as stream:
                subprocess.run(["xmake", "run", TARGET, args.mode, fixture, *flags],
                               stdout=stream, stderr=subprocess.STDOUT, check=True)
    check(root, args.stress, args.require, args.strict_warp)


def main():
    """Build in a transient workspace or recheck the reports without loading Warp."""
    parser = argparse.ArgumentParser(description=__doc__)
    io = parser.add_mutually_exclusive_group(required=True)
    io.add_argument("--output", type=Path, help="New or empty report directory")
    io.add_argument("--check", type=Path, help="Verify saved logs")
    parser.add_argument("--mode", choices=("cpu", "all"), default="cpu")
    parser.add_argument("--stress", action="store_true")
    parser.add_argument("--strict-warp", action="store_true",
                        help="Fail also on the reported portable angle differences from Warp CPU")
    parser.add_argument("--require", action="append", choices=sorted(BACKENDS), default=[])
    parser.add_argument("config", nargs=argparse.REMAINDER, help="Build options after --")
    args = parser.parse_args()
    try:
        if args.check:
            if args.config:
                parser.error("Build options do not apply to saved reports")
            check(args.check, args.stress, args.require, args.strict_warp)
            return 0
        parent = os.environ.get("NXR_TEST_RUN_DIR")
        if not parent:
            flags = args.config[1:] if args.config[:1] == ["--"] else args.config
            options = ["--output", str(args.output.resolve()), "--mode", args.mode]
            if args.stress:
                options.append("--stress")
            if args.strict_warp:
                options.append("--strict-warp")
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
