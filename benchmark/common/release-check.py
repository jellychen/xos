"""Verify a native release build and consume its relocated Common SDK from CMake."""

from __future__ import annotations

import os
from pathlib import Path
import subprocess
import sys


def verify_sdk(benchmark: Path, scratch: Path) -> None:
    """Install Common and build an external consumer without source-tree includes."""
    install = scratch / "install"
    sdk = scratch / "relocated Common SDK"
    build = scratch / "sdk-consumer"
    jobs = str(min(os.cpu_count() or 1, 8))

    subprocess.run(["xmake", "test", "-j", jobs, "common_tests/common"], check=True)
    subprocess.run(["xmake", "install", "-o", str(install), "common"], check=True)
    install.rename(sdk)

    license_file = sdk / "share/common/licenses/nlohmann-json/LICENSE.MIT"
    if not license_file.is_file():
        raise SystemExit("The installed SDK must include the nlohmann/json license.")

    subprocess.run(
        ["cmake", "-S", str(benchmark / "sdk-consumer"), "-B", str(build),
         f"-DCOMMON_SDK={sdk}", "-DCMAKE_BUILD_TYPE=Release"],
        check=True,
    )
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
    if scratch:
        verify_sdk(benchmark, Path(scratch))
        return 0
    return subprocess.call(
        [sys.executable, str(benchmark.parent / "run-clean.py"), "-y", "--common_only=y",
         "-m", "release", *sys.argv[1:], "--", sys.executable, str(script)]
    )


if __name__ == "__main__":
    sys.exit(main())
