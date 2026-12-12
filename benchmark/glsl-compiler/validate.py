"""Validate generated shader modules in an isolated benchmark build."""

import argparse
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
from tempfile import TemporaryDirectory


def check_sources(folder: Path, validator: str, compiler: str) -> None:
    """Use an independent compiler only in the test process."""
    counts = {"GLSL/ESSL": 0, "HLSL": 0}
    for path in sorted(folder.iterdir()):
        if not path.is_file():
            continue
        stage = path.name.split(".")[1]
        command = [compiler, "-S", stage]
        if path.suffix == ".hlsl":
            output = folder / "reference.spv"
            subprocess.run(
                [*command, "-D", "-V", "-e", "main", "-o", output, path], check=True
            )
            subprocess.run([validator, "--target-env", "vulkan1.0", output], check=True)
            counts["HLSL"] += 1
        elif path.suffix[1:].isdigit():
            subprocess.run([*command, path], check=True)
            counts["GLSL/ESSL"] += 1
    if not all(counts.values()):
        raise SystemExit("Missing source fixtures.")
    print(f"Compiled {counts['GLSL/ESSL']} GLSL/ESSL and {counts['HLSL']} HLSL shaders.")


def build_runner(folder: Path) -> Path:
    """Use Vulkan-Hpp only for the optional device tests on Linux and macOS."""
    runner = folder / "check-vulkan"
    command = [os.environ.get("CXX", "c++"), "-std=c++20"]
    if sdk := os.environ.get("VULKAN_SDK"):
        command.extend(["-I", str(Path(sdk) / "include")])
    source = Path(__file__).with_name("check-vulkan.cc")
    subprocess.run([*command, source, "-ldl", "-o", runner], check=True)
    return runner


def check_mismatches(runner: Path, inputs: Path, expected: Path, module: Path) -> None:
    """Require a precise failure for corrupted active data and a corrupted guard."""
    reference = expected.read_bytes()
    damaged = expected.with_suffix(".corrupt")
    for lane in (17, len(reference) // 4 - 2):
        data = bytearray(reference)
        data[lane * 4] ^= 1
        damaged.write_bytes(data)
        test = subprocess.run(
            [runner, inputs, damaged, module], capture_output=True, text=True, timeout=30
        )
        if test.returncode != 1 or f" lane {lane} expected " not in test.stderr:
            raise SystemExit(f"Vulkan checker missed corruption at lane {lane}: {test.stderr}")
    print("Detected injected mismatches in an active lane and a guard word.")


def check_raster(folder: Path, runner: Path, validator: str, compiler: str) -> None:
    """Compile the real Picasso pair without updating its checked-in shader assets."""
    root = Path(__file__).resolve().parents[2] / "components/picasso/xpu/backend/vulkan/shader"
    subprocess.run(["xmake", "build", "glsl-vk"], check=True)
    modules = []
    for stage in ("vert", "frag"):
        source = root / f"solid.{stage}"
        for name, command in (("local", ["xmake", "run", "glsl-vk"]), ("reference", [compiler])):
            output = folder / f"{name}.{stage}.spv"
            subprocess.run([*command, "-V", "-g0", str(source), "-o", str(output)], check=True)
            subprocess.run([validator, "--target-env", "vulkan1.0", output], check=True)
            modules.append(output)
    subprocess.run([runner, "--raster", *modules], check=True, timeout=30)


def check_kernels(folder: Path, validator: str, compiler: str, execute: bool) -> None:
    """Compare the original shader and all Vulkan-compatible translations with the CPU oracle."""
    kernels = sorted((folder / "semantic").glob("*.expected"))
    if not kernels:
        raise SystemExit("No semantic fixtures were exported.")
    runner = build_runner(folder) if execute else None
    if runner:
        check_raster(folder, runner, validator, compiler)
    modules = 0
    dispatches = 0
    lanes = 0
    identical = 0
    pairs = 0
    for expected in kernels:
        paths = [expected.with_suffix(".spv")]
        suffixes = [".comp"]
        if not expected.name.startswith("binary-"):
            suffixes.extend([".450", ".310", ".hlsl"])
        for suffix in suffixes:
            source = expected.with_suffix(suffix)
            output = source.with_suffix(suffix + ".spv")
            options = ["-D", "-e", "main"] if suffix == ".hlsl" else []
            subprocess.run(
                [compiler, "-V", "-S", "comp", *options, "-o", output, source], check=True
            )
            subprocess.run([validator, "--target-env", "vulkan1.0", output], check=True)
            paths.append(output)
        # The first two modules use the same source. Each must independently
        # match every CPU reference word, including the untouched guards.
        identical += paths[0].read_bytes() == paths[1].read_bytes()
        if runner:
            inputs = expected.parent / "input.bin"
            subprocess.run([runner, inputs, expected, *paths], check=True, timeout=30)
            if modules == 0:
                check_mismatches(runner, inputs, expected, paths[0])
            count = expected.stat().st_size // 4 - 2
            pairs += count
            dispatches += len(paths)
            lanes += len(paths) * count
            if expected.stem.startswith("binary-specialization-"):
                # Override both IDs on the same modules without recompilation.
                data = bytearray(inputs.read_bytes())
                for offset in range(0, count * 4, 4):
                    word, = struct.unpack_from("<I", data, offset)
                    struct.pack_into("<I", data, offset, ~(word + 17) & 0xffffffff)
                override = expected.with_suffix(".override")
                override.write_bytes(data)
                subprocess.run(
                    [runner, "--specialize", inputs, override, *paths], check=True, timeout=30
                )
                pairs += count
                dispatches += len(paths)
                lanes += len(paths) * count
        modules += len(paths)
    print(f"Checked {modules} compute modules across {len(kernels)} kernel variants.")
    print(f"Byte-identical SPIR-V pairs: {identical}/{len(kernels)}.")
    if runner:
        print(f"Matched {pairs} paired Vulkan outputs against glslang and the CPU oracle.")
        print(f"Verified {lanes} Vulkan results and {2 * dispatches} guard words.")


def main() -> None:
    """Keep all generated binaries inside the clean runner's scratch directory."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source", action="store_true", help="Compile all GLSL and HLSL fixtures")
    parser.add_argument("--vulkan", action="store_true", help="Compile and execute compute fixtures")
    parser.add_argument("--metal", action="store_true", help="Compile MSL and run the Metal kernel")
    args = parser.parse_args()
    validator = shutil.which("spirv-val")
    if not validator:
        raise SystemExit("Place spirv-val on PATH to run Vulkan validation.")
    with TemporaryDirectory() as directory:
        folder = Path(directory)
        environment = {**os.environ, "GLSL_SPIRV_DUMP": directory, "GLSL_SPIRV_BENCH": "1"}
        subprocess.run(["xmake", "build", "glsl-spir-v-tests"], check=True)
        subprocess.run(["xmake", "run", "glsl-spir-v-tests"], env=environment, check=True)
        modules = sorted(folder.rglob("*.spv"))
        if not modules:
            raise SystemExit("No modules were exported.")
        for module in modules:
            subprocess.run([validator, "--target-env", "vulkan1.2", module], check=True)
        print(f"Validated {len(modules)} modules for Vulkan 1.2.")
        if args.source or args.vulkan:
            compiler = shutil.which("glslangValidator") or shutil.which("glslang")
            if not compiler:
                raise SystemExit("Source validation requires glslangValidator or glslang on PATH.")
            check_sources(folder, validator, compiler)
            evaluator = Path(__file__).with_name("check-numeric.py")
            subprocess.run([sys.executable, evaluator, folder / "numeric", validator, compiler],
                           check=True)
            check_kernels(folder, validator, compiler, args.vulkan)
        if args.metal:
            script = Path(__file__).with_name("check-metal.swift")
            subprocess.run(["swift", script, *sorted(folder.rglob("*.metal"))], check=True)


if __name__ == "__main__":
    main()
