"""Build and verify a relocated net-proxy SDK in a disposable workspace."""

from __future__ import annotations

import argparse
import hashlib
import os
from pathlib import Path
import shutil
import subprocess
import sys
from tempfile import TemporaryDirectory
from zipfile import ZIP_DEFLATED, ZipFile


def Run(*command: str, cwd: Path) -> None:
    """Run a build or test command and stop the release check if it fails."""
    subprocess.run(command, cwd=cwd, check=True)


def WriteArchive(sdk: Path, destination: Path) -> None:
    """Save the validated SDK and print its SHA-256 digest without replacing an existing file."""
    destination.parent.mkdir(parents=True, exist_ok=True)
    with TemporaryDirectory(prefix="net-proxy-archive-", dir=destination.parent) as directory:
        staged = Path(directory) / "sdk.zip"
        with ZipFile(staged, "w", ZIP_DEFLATED) as archive:
            for file in sorted(sdk.rglob("*")):
                if file.is_file():
                    archive.write(file, file.relative_to(sdk))
        digest = hashlib.sha256(staged.read_bytes()).hexdigest()
        os.link(staged, destination)
    print(f"SDK archive {destination}\nSHA-256 {digest}", flush=True)


def Verify(arguments: argparse.Namespace, benchmark: Path, scratch: Path) -> None:
    """Exercise the producer and link a downstream application using only relocated files."""
    project = benchmark.parents[1]
    Run("xmake", "lua", str(benchmark / "platform-tests.lua"), cwd=project)
    if arguments.build_only:
        Run("xmake", "build", "net-proxy", cwd=project)
    else:
        Run("xmake", "test", "net_proxy_tests/net_proxy", cwd=project)

    staged = scratch / "install"
    sdk = scratch / "relocated SDK"
    Run("xmake", "install", "-o", str(staged), "net-proxy", cwd=project)
    staged.rename(sdk)
    packages = list(sdk.rglob("XOSNetProxyConfig.cmake"))
    if len(packages) != 1:
        raise SystemExit("The SDK must contain exactly one XOSNetProxyConfig.cmake.")
    consumer = scratch / "consumer"
    shutil.copytree(benchmark / "sdk-consumer", consumer)
    shutil.copy2(benchmark / "net-proxy-tests.cc", consumer)
    consumer_build = scratch / "consumer build"
    toolchain = (
        ["--toolchain", str(arguments.cmake_toolchain.resolve()),
         f"-DXOSNetProxy_DIR={packages[0].parent}"]
        if arguments.cmake_toolchain else []
    )
    Run(
        "cmake", "-S", str(consumer), "-B", str(consumer_build),
        "-DCMAKE_BUILD_TYPE=Release", f"-DCMAKE_PREFIX_PATH={sdk}",
        f"-DNET_PROXY_REQUIRE_GSETTINGS={'ON' if arguments.require_gsettings else 'OFF'}", *toolchain,
        cwd=scratch,
    )
    Run("cmake", "--build", str(consumer_build), "--config", "Release", cwd=scratch)

    if not arguments.build_only:
        Run(
            "ctest", "--test-dir", str(consumer_build), "-C", "Release", "--output-on-failure",
            cwd=scratch,
        )
    if arguments.native and sys.platform.startswith("linux"):
        Run("xmake", "run", "net_proxy_linux_smoke", cwd=project)
        Run("xmake", "run", "net_proxy_linux_tun_bench", cwd=project)
    if arguments.native and sys.platform == "win32":
        Run("xmake", "run", "net_proxy_windows_smoke", "--proxy", cwd=project)
        Run(
            "xmake", "run", "net_proxy_windows_smoke", "--wintun", str(arguments.wintun.resolve()),
            cwd=project,
        )
    uninstall = scratch / "uninstall SDK"
    shutil.copytree(sdk, uninstall)
    Run("xmake", "uninstall", f"--installdir={uninstall}", "net-proxy", cwd=project)
    if any(file.is_file() for file in uninstall.rglob("*")):
        raise SystemExit("Uninstall left files in the isolated net-proxy SDK.")
    if arguments.archive:
        WriteArchive(sdk, arguments.archive.absolute())
    if arguments.build_only:
        print("Relocated net-proxy SDK built successfully. Runtime checks were skipped.", flush=True)
    else:
        print("Relocated net-proxy SDK passed its downstream tests.", flush=True)


def Main() -> None:
    """Configure the isolated xmake producer, then verify its installation."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--archive", type=Path, help="Write a new SDK ZIP after runtime verification")
    parser.add_argument("--native", action="store_true", help="Run native smoke tests on Linux or Windows")
    parser.add_argument("--wintun", type=Path, help="Trusted Wintun DLL for Windows native acceptance")
    parser.add_argument("--require-gsettings", action="store_true",
                        help="Require the installed SDK to run the GNOME settings tests")
    parser.add_argument("--build-only", action="store_true", help="Build and link without executing tests")
    parser.add_argument("--cmake-toolchain", type=Path, help="Matching CMake toolchain for a cross build")
    parser.add_argument("--xmake-arg", action="append", default=[], help="Extra xmake configuration token")
    parser.add_argument("--verify-install", action="store_true", help=argparse.SUPPRESS)
    arguments = parser.parse_args()
    if arguments.build_only and (arguments.archive or arguments.native or arguments.require_gsettings):
        parser.error("--build-only cannot produce a verified archive or require runtime tests")
    if arguments.native and not (sys.platform.startswith("linux") or sys.platform == "win32"):
        parser.error("Native CLI tests are available on Linux and Windows. See native-acceptance.md.")
    if arguments.native and sys.platform == "win32" and (
        not arguments.wintun or not arguments.wintun.is_file()
    ):
        parser.error("--native on Windows requires --wintun with an existing Wintun DLL")
    if arguments.archive and arguments.archive.exists():
        parser.error("The archive path must be new")

    script = Path(__file__).resolve()
    benchmark = script.parent
    if arguments.verify_install:
        Verify(arguments, benchmark, Path(os.environ["NXR_TEST_RUN_DIR"]))
        return
    Run(
        sys.executable, str(benchmark.parent / "run-clean.py"), "--net_proxy_only=y",
        "-m", "release", *arguments.xmake_arg, "--",
        sys.executable, str(script), "--verify-install", *sys.argv[1:],
        cwd=benchmark.parents[1],
    )


if __name__ == "__main__":
    try:
        Main()
    except subprocess.CalledProcessError as error:
        sys.exit(error.returncode if error.returncode > 0 else 128 - error.returncode)
    except FileNotFoundError as error:
        raise SystemExit(str(error)) from None
