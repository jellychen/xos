"""Verify a native release build and consume its relocated Common SDK from CMake."""

from __future__ import annotations

import os
from pathlib import Path
import subprocess
import sys


def verify_sdk(benchmark: Path, scratch: Path, abseil_root: Path | None = None) -> None:
    """Install Common and build an external consumer without source-tree includes."""
    install = scratch / "install"
    sdk = scratch / "relocated Common SDK"
    build = scratch / "sdk-consumer"
    jobs = str(min(os.cpu_count() or 1, 8))

    subprocess.run(["xmake", "test", "-j", jobs, "common_tests/common"], check=True)
    subprocess.run(["xmake", "install", "-o", str(install), "common"], check=True)
    install.rename(sdk)

    if (sdk / "include/absl").exists():
        raise SystemExit("The Common SDK unexpectedly bundles Abseil headers.")

    licenses = sdk / "share/common/licenses"
    for license_file in (
        "nlohmann-json/LICENSE.MIT", "fmt/LICENSE"
    ):
        if not (licenses / license_file).is_file():
            raise SystemExit(f"The installed SDK is missing the license {license_file}.")

    configure = [
        "cmake", "-S", str(benchmark / "sdk-consumer"), "-B", str(build),
        f"-DCOMMON_SDK={sdk}", "-DCMAKE_BUILD_TYPE=Release",
    ]
    if abseil_root is not None:
        # Match the dependency used by xmake when the system has another release.
        configure.append(f"-Dabsl_ROOT:PATH={abseil_root}")
    subprocess.run(configure, check=True)
    subprocess.run(
        ["cmake", "--build", str(build), "--config", "Release", "--parallel", jobs],
        check=True,
    )
    subprocess.run(
        ["ctest", "--test-dir", str(build), "-C", "Release", "--output-on-failure"],
        check=True,
    )


def main() -> int:
    """Run the verification in the benchmark runner's disposable workspace."""
    script = Path(__file__).resolve()
    benchmark = script.parent
    scratch = os.environ.get("NXR_TEST_RUN_DIR")
    arguments = sys.argv[1:]
    if scratch:
        abseil_root = None
        for argument in arguments:
            if argument.startswith("--abseil_root="):
                value = argument.partition("=")[2]
                abseil_root = Path(value).resolve() if value else None
        verify_sdk(benchmark, Path(scratch), abseil_root)
        return 0
    return subprocess.call(
        [sys.executable, str(benchmark.parent / "run-clean.py"), "-y", "--common_only=y",
         "-m", "release", *arguments, "--", sys.executable, str(script), *arguments]
    )


if __name__ == "__main__":
    sys.exit(main())
