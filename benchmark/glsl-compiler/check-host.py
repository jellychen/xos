"""Execute both generated host languages and check the same fragment inputs independently."""

import os
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory


CXX_DRIVER = r"""
#include "shader.h"
#include <iostream>

/**
 * @brief Evaluates an input stream using the generated native shader.
 * @return Zero after processing every input triple.
 */
int main() {
    glsl_generated::Inputs inputs;
    auto& point = inputs.glsl_gl_FragCoord;
    while (std::cin >> point[0] >> point[1] >> inputs.glsl_gain) {
        const auto result = glsl_generated::Run(inputs);
        if (result.discarded) {
            std::cout << "discard\n";
        } else {
            const auto& color = result.outputs.glsl_color;
            std::cout << color[0] << ' ' << color[1] << ' ' << color[2] << ' ' << color[3] << '\n';
        }
    }
    return 0;
}
"""

JS_DRIVER = """
const lines = require("fs").readFileSync(0, "utf8").trim().split("\\n");
for (const line of lines) {
    const [x, y, gain] = line.split(" ").map(Number);
    const result = shader({gl_FragCoord: [x, y, 0, 0], gain});
    console.log(result.discarded ? "discard" : result.outputs.color.join(" "));
}
"""


def check(command: list[str], inputs: list[str], expected: list[str]) -> None:
    """Compare every lane, including the discard decision, with the host calculation."""
    result = subprocess.run(
        command, input="\n".join(inputs) + "\n", text=True, capture_output=True, timeout=30
    )
    if result.returncode:
        raise SystemExit(f"{command[0]} failed\n{result.stderr}")
    lines = result.stdout.splitlines()
    if len(lines) != len(inputs):
        raise SystemExit(f"Expected {len(inputs)} lines from {command[0]}, got {len(lines)}")
    for sample, want, got in zip(inputs, expected, lines):
        # Signed zero and positive zero are numerically equal for this fixture.
        if want != "discard" and got != "discard":
            if list(map(float, want.split())) == list(map(float, got.split())):
                continue
        if want != got:
            raise SystemExit(f"{command[0]} input {sample} expected {want}, got {got}")


def main() -> None:
    """Test overloads, swizzles, matrices, control flow and parameter copy-out."""
    inputs = []
    expected = []
    for x in range(-8, 9):
        for y in range(-8, 9):
            for gain in range(-2, 5):
                inputs.append(f"{x} {y} {gain}")
                # Swizzle before scaling. The inout call adds two before applying gain.
                color = f"{(2 * y + 3 * x + 2) * gain} {x} 6 5"
                expected.append("discard" if gain < 0 else color)

    with TemporaryDirectory() as directory:
        folder = Path(directory)
        subprocess.run(["xmake", "build", "codegen-tests"], check=True)
        subprocess.run(["xmake", "run", "codegen-tests", directory], check=True)
        driver = folder / "check.cc"
        driver.write_text(CXX_DRIVER, encoding="utf-8")
        executable = folder / "check"
        subprocess.run(
            [os.environ.get("CXX", "c++"), "-std=c++20", driver, "-o", executable], check=True
        )
        check([str(executable)], inputs, expected)
        script = folder / "check.js"
        source = (folder / "shader.js").read_text(encoding="utf-8")
        script.write_text(f"const shader = {source};\n{JS_DRIVER}", encoding="utf-8")
        check(["node", str(script)], inputs, expected)
    print(f"Verified {len(inputs)} fragment results in each of C++ and JavaScript.")


if __name__ == "__main__":
    main()
