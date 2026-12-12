"""Build, install, relocate, and test the subscriber SDK in a temporary directory."""

from __future__ import annotations

import argparse
import json
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory


def main() -> None:
    """Run the producer and installed-package consumer with the same CMake toolchain."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--toolchain", type=Path, help="CMake toolchain file for cross builds")
    parser.add_argument("--generator", help="CMake generator, such as Ninja")
    parser.add_argument("-D", dest="definitions", action="append", default=[], metavar="NAME=VALUE",
                        help="CMake cache entry, such as CMAKE_CROSSCOMPILING_EMULATOR")
    parser.add_argument("--expect-unsupported", action="store_true",
                        help="Require the inactive backend instead of the full event bus")
    parser.add_argument("--build-only", action="store_true",
                        help="Verify compilation, linking and installation without running tests")
    arguments = parser.parse_args()

    benchmark = Path(__file__).resolve().parent
    source = benchmark.parents[1] / "components" / "subscriber"
    configure = ["-DCMAKE_BUILD_TYPE=Release"]
    for definition in arguments.definitions:
        configure.append("-D" + definition)
    if arguments.toolchain:
        configure.extend(["--toolchain", str(arguments.toolchain.resolve())])
    if arguments.generator:
        configure.extend(["-G", arguments.generator])

    def build(source_dir: Path, build_dir: Path, *options: str) -> None:
        subprocess.run(["cmake", "-S", str(source_dir), "-B", str(build_dir),
                        *configure, *options], check=True)
        subprocess.run(["cmake", "--build", str(build_dir), "--config", "Release"], check=True)
        if not arguments.build_only:
            ctest = ["ctest", "--test-dir", str(build_dir), "-C", "Release"]
            listing = subprocess.check_output([*ctest, "--show-only=json-v1"], text=True)
            if not json.loads(listing)["tests"]:
                raise SystemExit("No runnable tests. Configure an emulator or use --build-only.")
            subprocess.run([*ctest, "--output-on-failure"], check=True)

    with TemporaryDirectory(prefix="subscriber-release-") as directory:
        work = Path(directory)
        producer = work / "producer"
        prefix = work / "install"
        sdk = work / "relocated-sdk"
        build(source, producer, "-DBUILD_TESTING=ON")
        subprocess.run(["cmake", "--install", str(producer), "--config", "Release",
                        "--prefix", str(prefix)], check=True)
        prefix.rename(sdk)
        packages = list(sdk.rglob("XOSSubscriberConfig.cmake"))
        if len(packages) != 1:
            raise SystemExit("The installed SDK must contain exactly one XOSSubscriber package.")
        build(benchmark / "sdk-consumer", work / "consumer",
              f"-DXOSSubscriber_DIR={packages[0].parent}",
              f"-DXOS_SUBSCRIBER_EXPECT_UNSUPPORTED={arguments.expect_unsupported}")

    if arguments.build_only:
        print("Subscriber SDK build and relocation passed (runtime tests skipped).")
    else:
        print("Subscriber SDK build, relocation, and runtime tests passed.")


if __name__ == "__main__":
    main()
