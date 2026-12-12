"""Verify a native release build and consume its relocated Common SDK from CMake."""

from __future__ import annotations

import os
from pathlib import Path
import re
import subprocess
import sys


def verify_modules() -> None:
    """Run every registered Common module in its own process."""
    # Keep Xmake's SDK detection and incremental build messages out of the module inventory.
    command = ["xmake", "run", "--quiet", "common_tests"]
    modules = subprocess.check_output([*command, "--list-modules"], text=True).splitlines()
    if (not modules or len(set(modules)) != len(modules)
            or any(not re.fullmatch(r"[a-z][a-z-]*", module) for module in modules)):
        raise SystemExit(f"Invalid Common module inventory: {modules!r}")

    failures = []
    for module in modules:
        try:
            result = subprocess.run([*command, "--module", module], timeout=90, check=False)
            status = "PASS" if result.returncode == 0 else f"FAIL ({result.returncode})"
        except subprocess.TimeoutExpired:
            status = "TIMEOUT"
        if status != "PASS":
            failures.append(module)
        print(f"MODULE {module} {status}", flush=True)

    print(f"COMMON_MODULES={len(modules) - len(failures)}/{len(modules)}", flush=True)
    if failures:
        raise SystemExit("Common module checks failed: " + ", ".join(failures))


def verify_sdk(benchmark: Path, scratch: Path, dependency_roots: dict[str, Path]) -> None:
    """Install Common and build an external consumer without source-tree includes."""
    install = scratch / "install"
    sdk = scratch / "relocated Common SDK"
    build = scratch / "sdk-consumer"
    jobs = str(min(os.cpu_count() or 1, 8))

    subprocess.run(["xmake", "build", "-j", jobs, "common_tests"], check=True)
    verify_modules()
    # The combined run also catches process-wide state left behind by a previous module.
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
    # Point the external consumer at the same explicitly selected SDKs as xmake.
    configure.extend(f"-D{name}:PATH={path}" for name, path in dependency_roots.items())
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
        root_options = {"--abseil_root": "absl_ROOT", "--tbb_root": "TBB_ROOT"}
        dependency_roots = {}
        for argument in arguments:
            option, _, value = argument.partition("=")
            if option in root_options:
                name = root_options[option]
                if value:
                    dependency_roots[name] = Path(value).resolve()
                else:
                    dependency_roots.pop(name, None)
        verify_sdk(benchmark, Path(scratch), dependency_roots)
        return 0
    return subprocess.call(
        [sys.executable, str(benchmark.parent / "run-clean.py"), "-y", "--common_only=y",
         "-m", "release", *arguments, "--", sys.executable, str(script), *arguments]
    )


if __name__ == "__main__":
    sys.exit(main())
