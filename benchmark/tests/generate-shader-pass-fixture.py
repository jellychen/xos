"""Build the Vulkan stages in the custom fullscreen benchmarks."""

import argparse
from pathlib import Path
import re
import struct
import subprocess
from tempfile import TemporaryDirectory


def main():
    """Compile both GLSL stages and write deterministic native-endian word literals."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--compiler", default="glslangValidator")
    parser.add_argument("--validator", default="spirv-val")
    parser.add_argument("--fixture", choices=("shader-pass", "tone-mapping"), default="shader-pass")
    args = parser.parse_args()
    fixture = Path(__file__).resolve().parent
    stem = f"{args.fixture}-fixture"
    symbol = "kShaderFixture" if args.fixture == "shader-pass" else "kToneMappingFixture"
    stages = (("vert", "Vertex"), ("frag", "Fragment"))
    if args.fixture == "tone-mapping":
        stages = stages[1:]
    sources = (fixture / f"{stem}.h").read_text()
    declarations = []
    with TemporaryDirectory(prefix="nxr-shader-fixture-") as directory:
        for stage, name in stages:
            text = re.search(rf'{symbol}{name} = R"glsl\((.*?)\)glsl";', sources, re.S)[1]
            shader = Path(directory) / f"fixture.{stage}"
            shader.write_text(text.replace("#version 300 es", "#version 450\n#define NXR_VULKAN 1"))
            binary = shader.with_suffix(".spv")
            subprocess.run([args.compiler, "-V", "--target-env", "vulkan1.1", "-Os",
                            "-o", str(binary), str(shader)], check=True)
            subprocess.run([args.validator, "--target-env", "vulkan1.1", str(binary)], check=True)
            words = [word[0] for word in struct.iter_unpack("<I", binary.read_bytes())]
            rows = [
                "    " + ", ".join(f"0x{word:08x}" for word in words[i:i + 8]) + ","
                for i in range(0, len(words), 8)
            ]
            declarations.append(f"inline constexpr std::uint32_t {symbol}{name}Spirv[] = {{\n"
                                + "\n".join(rows) + "\n};\n")
    guard = f"NXR_BENCHMARK_{stem.replace('-', '_').upper()}_SPIRV_H"
    (fixture / f"{stem}-spirv.h").write_text(
        f"/**\n * @file {stem}-spirv.h\n"
        " * @brief Generated Vulkan shader stages. Run generate-shader-pass-fixture.py to update.\n"
        " */\n\n"
        f"#ifndef {guard}\n"
        f"#define {guard}\n\n"
        "#include <cstdint>\n\nnamespace XOS::Nerion::Benchmark {\n\n"
        + "\n".join(declarations) + "\n}  // namespace XOS::Nerion::Benchmark\n#endif\n")


if __name__ == "__main__":
    main()
