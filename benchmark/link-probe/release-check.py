"""Verify native loopback diagnostics and an installed and relocated Link Probe SDK."""

from __future__ import annotations

import argparse
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory


def main() -> None:
    """Use the same toolchain for the library and the installed-package consumer."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--toolchain", type=Path, help="CMake toolchain file for cross builds")
    parser.add_argument("--build-only", action="store_true", help="Build all targets without running tests")
    coverage = parser.add_mutually_exclusive_group()
    coverage.add_argument("--require-loopback", action="store_true",
                          help="Fail if native IPv4 or IPv6 TCP or ICMP loopback is unavailable")
    coverage.add_argument("--expect-unsupported", action="store_true",
                          help="Fail if the installed SDK reports or links a native backend")
    parser.add_argument("-D", dest="definitions", action="append", default=[], metavar="NAME=VALUE",
                        help="Additional CMake cache entry")
    args = parser.parse_args()
    benchmark = Path(__file__).resolve().parent
    source = benchmark.parents[1] / "components" / "link-probe"
    options = ["-DCMAKE_BUILD_TYPE=Release", *("-D" + entry for entry in args.definitions)]
    if args.toolchain:
        options.extend(["--toolchain", str(args.toolchain.resolve())])

    def build(source_dir: Path, build_dir: Path, *extra: str) -> None:
        subprocess.run(["cmake", "-S", source_dir, "-B", build_dir, *options, *extra], check=True)
        subprocess.run(["cmake", "--build", build_dir, "--config", "Release", "--parallel", "4"],
                       check=True)

    def test(build_dir: Path, *extra: str) -> int:
        return subprocess.run(["ctest", "--test-dir", build_dir, "-C", "Release", "--verbose",
                               "--output-on-failure", *extra], check=False).returncode

    with TemporaryDirectory(prefix="link-probe-release-") as directory:
        work = Path(directory)
        prefix = work / "install"
        sdk = work / "relocated SDK"
        producer = work / "producer"
        consumer = work / "consumer"
        strict = "ON" if args.require_loopback else "OFF"
        build(source, producer, "-DXOS_LINK_PROBE_BUILD_TESTS=ON",
              f"-DXOS_LINK_PROBE_REQUIRE_LOOPBACK={strict}")
        subprocess.run(["cmake", "--install", producer, "--config", "Release", "--prefix", prefix],
                       check=True)
        prefix.rename(sdk)
        packages = list(sdk.rglob("XOSLinkProbeConfig.cmake"))
        if len(packages) != 1:
            raise SystemExit("The installed SDK must contain exactly one XOSLinkProbe package.")
        fallback = "ON" if args.expect_unsupported else "OFF"
        build(benchmark / "sdk-consumer", consumer, f"-DXOSLinkProbe_DIR={packages[0].parent}",
              f"-DXOS_LINK_PROBE_EXPECT_UNSUPPORTED={fallback}")
        if not args.build_only:
            # Unsupported targets deliberately register only the installed consumer test.
            native_status = test(producer, "--no-tests=" + ("error" if args.require_loopback else "ignore"))
            consumer_status = test(consumer, "--no-tests=error")
            if native_status or consumer_status:
                raise SystemExit(native_status or consumer_status)


if __name__ == "__main__":
    main()
