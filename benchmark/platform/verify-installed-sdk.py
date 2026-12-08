"""Verify a configured Platform build from a relocated SDK installation."""

import argparse
from pathlib import Path
import shutil
import subprocess
import tempfile


ROOT = Path(__file__).resolve().parents[2]
PLATFORM = ROOT / "components/platform"
CONSUMER = ROOT / "benchmark/tests/platform-sdk-consumer"


def verify(directory: Path, options: argparse.Namespace) -> None:
    """Install, relocate, find and link the SDK, then run its platform checks when requested."""
    xmake = ["-P", str(PLATFORM)]
    subprocess.run(["xmake", "build", *xmake, "platform_backend"], check=True)
    installed = directory / "initial"
    subprocess.run(
        ["xmake", "install", *xmake, "-o", str(installed), "platform_backend"], check=True
    )
    sdk = directory / "relocated SDK"
    installed.rename(sdk)
    config = sdk / "lib/cmake/NXRPlatform"
    build = directory / "consumer"
    configure = [
        "cmake", "-S", str(CONSUMER), f"-DNXRPlatform_DIR={config}",
        "-DCMAKE_BUILD_TYPE=Release", *options.cmake_arg,
    ]
    subprocess.run([*configure, "-B", str(build)], check=True)
    subprocess.run(["cmake", "--build", str(build), "--config", "Release"], check=True)

    # Check that an incompatible request reached the installed package and was rejected.
    rejected = subprocess.run(
        [*configure, "-B", str(directory / "incompatible"), "-DPLATFORM_SDK_REQUIRED_VERSION=99.0"],
        stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, check=False,
    )
    if (rejected.returncode == 0 or 'compatible with requested version "99.0"' not in rejected.stdout
            or "NXRPlatformConfig.cmake, version:" not in rejected.stdout
            or "version: unknown" in rejected.stdout):
        raise RuntimeError(f"Unexpected result for an incompatible SDK version:\n{rejected.stdout}")

    if not options.link_only:
        subprocess.run(
            ["ctest", "--test-dir", str(build), "-C", "Release", "--output-on-failure", "--no-tests=error"],
            check=True,
        )
    for group in options.group:
        subprocess.run(["xmake", "test", *xmake, f"--group={group}"], check=True)
    if options.sdk_output:
        shutil.copytree(sdk, options.sdk_output)


def main() -> None:
    """Run against the xmake configuration selected by the caller."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--group", action="append", default=[], help="Run an xmake test group")
    parser.add_argument("--cmake-arg", action="append", default=[], help="CMake toolchain option")
    parser.add_argument("--link-only", action="store_true", help="Skip CTest for cross builds")
    parser.add_argument("--sdk-output", type=Path, help="Copy the checked SDK to a new directory")
    options = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="nxr-platform-sdk-") as directory:
        verify(Path(directory), options)


if __name__ == "__main__":
    main()
