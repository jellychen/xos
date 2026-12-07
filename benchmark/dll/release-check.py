"""Run DLL integration tests and verify the relocated installed SDK on a desktop host."""

from pathlib import Path
import os
import shutil
import subprocess
import sys


def verify_install(benchmark: Path, scratch: Path) -> None:
    """Build and run the full DLL test against only the relocated SDK headers and archive."""
    project = benchmark.parents[1]

    def xmake(*arguments: str, cwd: Path = project, **options: object) -> None:
        subprocess.run(["xmake", *arguments], cwd=cwd, check=True, **options)

    xmake("test")
    fixture_names = {
        "dll_fixture.dll", "libdll_fixture.dll", "libdll_fixture.so", "libdll_fixture.dylib"
    }
    fixtures = [
        file for file in (scratch / "build").rglob("*")
        if file.is_file() and file.name in fixture_names
    ]
    if len(fixtures) != 1:
        raise SystemExit(f"Expected one shared library fixture, found {len(fixtures)}")

    staging = scratch / "sdk"
    xmake("install", "-o", str(staging), "dll")
    staging.rename(scratch / "relocated SDK")

    consumer = scratch / "consumer"
    shutil.copytree(benchmark / "sdk-consumer", consumer)
    for source in ("dll-tests.cc", "fixture-api.h"):
        shutil.copy2(benchmark / "tests" / source, consumer / source)
    environment = {**os.environ, "XMAKE_CONFIGDIR": str(scratch / "consumer-config")}
    xmake("f", "-m", "release", "--ccache=n", cwd=consumer, env=environment)
    xmake("build", "dll_sdk_consumer", cwd=consumer, env=environment)
    xmake("run", "dll_sdk_consumer", str(fixtures[0]), cwd=consumer, env=environment)
    print("Relocated DLL SDK passed the downstream integration test.", flush=True)


def main() -> int:
    """Run the release check within the repository's disposable build environment."""
    script = Path(__file__).resolve()
    benchmark = script.parent
    if sys.argv[1:] == ["--verify-install"]:
        verify_install(benchmark, Path(os.environ["NXR_TEST_RUN_DIR"]))
        return 0
    if sys.platform not in {"darwin", "linux", "win32"}:
        raise SystemExit("The DLL release check requires a macOS, Linux, or Windows host.")
    return subprocess.run(
        [sys.executable, str(benchmark.parent / "run-clean.py"), "--dll_only=y", "-m", "release",
         "--", sys.executable, str(script), "--verify-install"],
        cwd=benchmark.parents[1],
        check=False,
    ).returncode


if __name__ == "__main__":
    sys.exit(main())
