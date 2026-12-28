"""Compare typed quaternion operations and complete input gradients against Warp CPU."""

import argparse
import os
from pathlib import Path
import runpy
import subprocess
import sys
from tempfile import TemporaryDirectory

HERE = Path(__file__).resolve().parent
LAYOUT = runpy.run_path(str(HERE / "quaternion-angle-layout.py"))
BACKENDS = runpy.run_path(str(HERE / "audit.py"))["BACKENDS"]
TARGET = "parallix_quaternion_angle"


def check(root, stress, require):
    """Keep portable and native logs separate and validate all reported host paths."""
    portable = hosts = ()
    for large in ([False, True] if stress else [False]):
        tail = "-stress.log" if large else ".log"
        devices = LAYOUT["verify_portable"](root / ("portable" + tail), portable, BACKENDS, large)
        native = LAYOUT["verify"](root / ("host" + tail), devices, large)
        if (hosts and (hosts != native or portable != devices)
                or set(native) != {device for device in devices if device[0] in LAYOUT["HOSTS"]}):
            raise ValueError("Changed quaternion host or device roster")
        hosts, portable = native, devices
    missing = set(require) - {name for name, _ in portable}
    if missing:
        raise ValueError(f"Missing quaternion targets {sorted(missing)}")
    for name, index in portable:
        modes = "portable and host" if (name, index) in hosts else "portable"
        print(f"{name}[{index}] {modes} quaternion checks passed")


def run(args, tmp):
    """Generate each independent Warp reference once and use it in both math modes."""
    root = args.output
    root.mkdir(parents=True, exist_ok=True)
    if any(root.iterdir()):
        raise ValueError("Use an empty quaternion report directory")
    subprocess.run(["xmake", "build", TARGET], check=True)
    for large in ([False, True] if args.stress else [False]):
        tail = "-stress.log" if large else ".log"
        fixture = tmp / "angles.txt"
        command = [sys.executable, "-I", HERE / "quaternion-angle-reference.py", "--output", fixture]
        if large:
            command.append("--stress")
        with (root / ("warp" + tail)).open("x", encoding="utf-8") as stream:
            env = dict(os.environ, WARP_CACHE_PATH=str(tmp / "warp"))
            subprocess.run(command, stdout=stream, stderr=subprocess.STDOUT, env=env, check=True)
        for label, mode in (("host", args.mode), ("portable", "portable" if args.mode == "all" else "portable-cpu")):
            with (root / (label + tail)).open("x", encoding="utf-8") as stream:
                subprocess.run(["xmake", "run", TARGET, mode, fixture],
                               stdout=stream, stderr=subprocess.STDOUT, check=True)
    check(root, args.stress, args.require)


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
