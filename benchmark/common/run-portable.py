"""Build and exercise the portable SDK inside benchmark/run-clean.py."""

import argparse
import os
from pathlib import Path
import subprocess


def run_test(directory: Path, name: str, scratch: Path) -> None:
    """Run one native executable, Emscripten loader or standalone WASI module."""
    binaries = [
        path for path in directory.rglob(name + "*")
        if path.is_file() and path.name in {name, name + ".exe", name + ".wasm", name + ".js"}
    ]
    # Emscripten emits both files. Only the JavaScript loader provides its host imports.
    scripts = [path for path in binaries if path.suffix == ".js"]
    binary, = scripts or binaries
    # Some WASI toolchains omit the extension from the linked CMake executable.
    with binary.open("rb") as stream:
        wasm = stream.read(4) == b"\0asm"
    if wasm:
        command = ["node", "-e", """
            const { WASI } = require('node:wasi');
            const wasi = new WASI({ version: 'preview1' });
            const moduleBytes = require('node:fs').readFileSync(process.argv[1]);
            const instance = new WebAssembly.Instance(new WebAssembly.Module(moduleBytes),
                { wasi_snapshot_preview1: wasi.wasiImport });
            process.exitCode = wasi.start(instance);
        """, str(binary)]
    elif binary.suffix == ".js":
        command = ["node", str(binary)]
    else:
        command = [str(binary)]
    subprocess.run(command, cwd=scratch, check=True, timeout=60)


def main() -> None:
    """Test the build tree and a CMake consumer of the installed headers and archive."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cmake-toolchain", type=Path, help="CMake toolchain for a cross target")
    args = parser.parse_args()
    scratch = Path(os.environ["NXR_TEST_RUN_DIR"])
    subprocess.run(["xmake", "build", "-j", "4", "common_tests"], check=True)
    run_test(scratch / "build", "common_tests", scratch)
    sdk = scratch / "sdk"
    subprocess.run(["xmake", "install", "-o", str(sdk), "common"], check=True)
    source = Path(__file__).resolve().parent / "sdk-consumer"
    build = scratch / "consumer"
    configure = [
        "cmake", "-S", str(source), "-B", str(build), f"-DCOMMON_SDK={sdk}",
        "-DCMAKE_BUILD_TYPE=Release", "-DCOMMON_EXPECT_PORTABLE=ON",
    ]
    if args.cmake_toolchain:
        configure.append(f"-DCMAKE_TOOLCHAIN_FILE={args.cmake_toolchain.resolve()}")
    subprocess.run(configure, check=True)
    subprocess.run(["cmake", "--build", str(build), "--config", "Release", "-j", "4"], check=True)
    run_test(build, "common_sdk_consumer", scratch)


if __name__ == "__main__":
    main()
