#!/usr/bin/env python3
"""Verify native and unsupported USB backend selection without requiring every target SDK."""

from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import argparse
import re
import subprocess
import sys


ROOT = Path(__file__).resolve().parents[2]
PROJECT = ROOT / "components" / "usb"
SOURCES = {
    "windows": "windows-discovery.cc",
    "macos": "macos-discovery.cc",
    "linux": "linux-discovery.cc",
    "webusb": "webusb-discovery.cc",
    "unsupported": "unsupported.cc",
}
NATIVE = {
    "Windows": "windows", "macOS": "macos", "Linux": "linux", "Android": "linux",
    "Wear OS": "linux", "Emscripten": "webusb",
}
UNSUPPORTED = (
    "iOS", "iPadOS", "watchOS", "tvOS", "visionOS", "HarmonyOS/OpenHarmony",
    "FreeBSD", "NetBSD", "OpenBSD", "DragonFly BSD", "BSD", "Solaris", "AIX", "Haiku",
    "Cygwin", "WASI", "Generic",
)


def check(case, toolchain):
    """Check the compiled source selection and the WASI exception policy."""
    target, backend, options = case
    command = [
        sys.executable, str(ROOT / "benchmark" / "run-clean.py"),
        "-P", str(PROJECT), "-p", "cross", "--toolchain=" + toolchain,
        "--target_os=" + target, *options,
        "--", "xmake", "show", "-P", str(PROJECT), "-t", "usb",
    ]
    run = subprocess.run(command, text=True, capture_output=True, check=False)
    output = re.sub(r"\x1b\[[0-9;]*m", "", run.stdout + run.stderr).replace("\\", "/")
    label = " ".join((target, *options))
    if run.returncode:
        return f"{label}: configuration failed\n" + "\n".join(output.splitlines()[-6:])
    backends = {name for name, source in SOURCES.items() if "backend/" + source in output}
    if backends != {backend}:
        return f"{label}: expected {backend}, got {sorted(backends)}"
    if target == "WASI" and ("-fno-exceptions" not in output or "-sASYNCIFY" in output):
        return f"{label}: incorrect WASI flags"
    return None


def main():
    """Run each isolated target check and report all failures together."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--toolchain", default="clang", help="Available xmake cross toolchain")
    parser.add_argument("-j", "--jobs", type=int, default=2)
    args = parser.parse_args()
    if args.jobs < 1:
        parser.error("--jobs must be positive")
    cases = [(target, backend, ()) for target, backend in NATIVE.items()]
    cases.extend((target, "unsupported", ()) for target in UNSUPPORTED)
    cases.extend([
        ("macosx", "macos", ()), ("mingw", "windows", ()),
        ("wasm", "webusb", ()), ("OpenHarmony", "unsupported", ()),
        ("unrecognized-target", "unsupported", ()),
        ("Windows", "unsupported", ("--usb_backend=none",)),
    ])
    with ThreadPoolExecutor(args.jobs) as workers:
        failures = [reason for reason in workers.map(lambda case: check(case, args.toolchain), cases)
                    if reason]
    for failure in failures:
        print(failure, file=sys.stderr)
    print(f"{len(cases)} USB target configurations checked, {len(failures)} failed")
    return bool(failures)


if __name__ == "__main__":
    sys.exit(main())
