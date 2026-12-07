"""Build the Vulkan stages in the custom image-pass benchmark."""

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
    args = parser.parse_args()
    fixture = Path(__file__).resolve().parent
    sources = (fixture / "shader-pass-fixture.h").read_text()
    declarations = []
    with TemporaryDirectory(prefix="nxr-shader-fixture-") as directory:
        for stage, name in (("vert", "Vertex"), ("frag", "Fragment")):
            text = re.search(rf'kShaderFixture{name} = R"glsl\((.*?)\)glsl";', sources, re.S)[1]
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
            declarations.append(f"inline constexpr std::uint32_t kShaderFixture{name}Spirv[] = {{\n"
                                + "\n".join(rows) + "\n};\n")
    (fixture / "shader-pass-fixture-spirv.h").write_text(
        "/**\n * @file shader-pass-fixture-spirv.h\n"
        " * @brief Generated Vulkan shader stages. Run generate-shader-pass-fixture.py to update.\n"
        " */\n\n"
        "#ifndef NXR_BENCHMARK_SHADER_PASS_FIXTURE_SPIRV_H\n"
        "#define NXR_BENCHMARK_SHADER_PASS_FIXTURE_SPIRV_H\n\n"
        "#include <cstdint>\n\nnamespace XOS::Nerion::Benchmark {\n\n"
        + "\n".join(declarations) + "\n}  // namespace XOS::Nerion::Benchmark\n#endif\n")


if __name__ == "__main__":
    main()
