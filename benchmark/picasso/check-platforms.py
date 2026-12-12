#!/usr/bin/env python3
"""Check target selection and native window options without linking against foreign SDKs."""

import argparse
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import re
import subprocess
import sys


ROOT = Path(__file__).resolve().parents[2]
PROJECT = ROOT / "components" / "picasso"

# Keep expected protocols independent of the build descriptions under platform/.
PROTOCOLS = {
    "windows": "WIN32",
    "macos": "APPKIT",
    "linux": "X11 WAYLAND",
    "android": "ANDROID_WINDOW",
    "wearos": "ANDROID_WINDOW",
    "ios": "UIKIT",
    "ipados": "UIKIT",
    "watchos": "WATCHKIT",
    "tvos": "UIKIT",
    "visionos": "UIKIT",
    "harmonyos": "HARMONY_WINDOW",
    "openharmony": "HARMONY_WINDOW",
    "freebsd": "X11 WAYLAND",
    "netbsd": "X11 WAYLAND",
    "openbsd": "X11 WAYLAND",
    "dragonfly": "X11 WAYLAND",
    "bsd": "X11 WAYLAND",
    "solaris": "X11",
    "aix": "X11",
    "haiku": "HAIKU",
    "cygwin": "WIN32",
    "emscripten": "WEB_CANVAS",
    "wasi": "",
    "generic": "",
}
WINDOW_PROTOCOLS = set(" ".join(PROTOCOLS.values()).split())


def cases():
    """Cover every profile, shared SDK aliases, option overrides and unknown cross targets."""
    for name, protocols in PROTOCOLS.items():
        yield name, name, protocols, ()
    for alias, name in (
        ("Wear OS", "wearos"),
        ("iPadOS", "ipados"),
        ("applexros", "visionos"),
        ("appletvos", "tvos"),
        ("DragonFly BSD", "dragonfly"),
        ("HarmonyOS/OpenHarmony", "harmonyos"),
        ("ohos", "openharmony"),
        ("wasm", "emscripten"),
        ("rtos", "generic"),
    ):
        yield alias, name, PROTOCOLS[name], ()
    yield "msys", "cygwin", "WIN32 X11", ("--picasso_x11=y",)
    yield "freebsd", "freebsd", "X11", ("--picasso_wayland=n",)
    yield "linux", "linux", "WAYLAND", ("--picasso_x11=n",)
    yield "macosx", "macos", "", ("--picasso_native_window=n",)
    yield "iphoneos", "ipados", "UIKIT", ("--picasso_backend=ipados",)
    yield "android", "wearos", "ANDROID_WINDOW", ("--picasso_backend=wearos",)


def check(case, toolchain):
    """Load an isolated xmake configuration and check the library's public feature flags."""
    target, name, protocols, options = case
    native = [] if "--picasso_native_window=n" in options else ["--picasso_native_window=y"]
    command = [
        sys.executable, str(ROOT / "benchmark" / "run-clean.py"),
        "-P", str(PROJECT), "-p", "cross", "-a", "arm64", "-m", "release",
        "--toolchain=" + toolchain, "--target_os=" + target, *native, *options,
        "--", "xmake", "show", "-P", str(PROJECT), "-t", "picasso",
    ]
    run = subprocess.run(command, capture_output=True, text=True, check=False)
    label = " ".join((target, *options))
    if run.returncode:
        details = re.sub(r"\x1b\[[0-9;]*m", "", run.stdout + run.stderr).splitlines()
        return f"{label} configuration failed\n" + "\n".join(details[-6:])
    flags = set(re.findall(r"XOS_PICASSO_HAS_([A-Z0-9_]+)=1", run.stdout))
    if f'XOS_PICASSO_TARGET_NAME="{name}"' not in run.stdout:
        return f"{label} did not select {name}"
    adapters = flags & WINDOW_PROTOCOLS
    if adapters != set(protocols.split()):
        return f"{label} reported unexpected adapters {sorted(adapters)}"
    if ("FILE_IO" in flags) != (name != "wasi"):
        return f"{label} used the wrong default filesystem policy"
    if name == "wasi" and "XOS_PICASSO_NO_EXCEPTIONS=1" not in run.stdout:
        return f"{label} requires exceptions"
    return None


def main():
    """Run independent configuration checks and report every mismatch together."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--toolchain", default="clang", help="Available xmake cross toolchain")
    parser.add_argument("-j", "--jobs", type=int, default=2, help="Concurrent configurations")
    args = parser.parse_args()
    if args.jobs < 1:
        parser.error("--jobs must be positive")
    tests = list(cases())
    with ThreadPoolExecutor(args.jobs) as pool:
        results = list(pool.map(lambda case: check(case, args.toolchain), tests))
    failures = [message for message in results if message]
    for failure in failures:
        print(failure, file=sys.stderr)
    print(f"{len(PROTOCOLS)} profiles, {len(tests)} configuration checks, {len(failures)} failed")
    return int(bool(failures))


if __name__ == "__main__":
    sys.exit(main())
