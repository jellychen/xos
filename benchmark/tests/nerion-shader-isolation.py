"""Check that each Nerion backend owns its shader sources and generated code."""

from collections import defaultdict
from pathlib import Path
import re
import sys


ROOT = Path(__file__).resolve().parents[2] / "components" / "nerion"
STAGES = {".comp", ".cu", ".frag", ".glsl", ".hlsl", ".metal", ".spv", ".vert", ".wgsl"}
SOURCE = re.compile(
    r'R"(?:shader|glsl|metal|msl|hlsl|wgsl)\(|#version\s+[34]\d\d|'
    r'#include <metal_stdlib>|:\s*SV_(?:Target|Position)\b|gl_(?:Position|FragCoord)\b'
)
LITERAL = re.compile(r'\binline constexpr (?:char|auto) (\w+)(?:\[\])?\s*=\s*R"')
INCLUDE = re.compile(r'^\s*#\s*include\s+"([^"]+)"', re.MULTILINE)


def owner(path):
    """Return the module and backend for an implementation file, excluding public headers."""
    parts = path.parts
    if len(parts) >= 4 and parts[1] == "backend":
        return parts[0], parts[2]
    return None


def check():
    """Reject misplaced code, cross-backend imports and colliding inline shader names."""
    errors = []
    symbols = defaultdict(set)
    counts = defaultdict(int)
    for path in sorted(ROOT.rglob("*")):
        if not path.is_file():
            continue
        relative = path.relative_to(ROOT)
        if "vendor" in relative.parts or "third_party" in relative.parts:
            continue
        backend = owner(relative)
        stage = path.suffix in STAGES or path.name.endswith("-spirv.h")
        if not stage and path.suffix not in {".cc", ".h", ".mm", ".py"}:
            continue
        text = "" if path.suffix == ".spv" else path.read_text()
        if stage or SOURCE.search(text) or LITERAL.search(text):
            if not backend or relative.parts[3] != "shader" or path.is_symlink():
                errors.append(f"{relative}: expected a backend-local shader file")
            else:
                counts[backend] += 1
            for name in LITERAL.findall(text):
                symbols[name].add(relative)
        for name in INCLUDE.findall(text):
            dependency = (path.parent / name).resolve()
            if not dependency.is_relative_to(ROOT):
                continue
            target = dependency.relative_to(ROOT)
            if "shader" in target.parts and (not backend or owner(target) != backend):
                errors.append(f"{relative}: imports {target}")
            if "shader" in target.parts and not dependency.is_file():
                errors.append(f"{relative}: missing {target}")
        if backend and path.suffix == ".py" and "shader" in relative.parts:
            # Generators may inspect C++ uniform capacities, never a foreign shader tree.
            for line in text.splitlines():
                if re.search(r'\.parents?(?:\[\d+\])?\s*/', line) and not re.search(
                    r'\.parents\[2\] / "(?:scene-lighting|shadow-uniforms)\.h"', line
                ):
                    errors.append(f"{relative}: nonlocal generator path {line.strip()}")
    for name, files in symbols.items():
        if len({owner(f) for f in files}) > 1:
            errors.append(f"{name}: exported by multiple backends {sorted(map(str, files))}")
    for backend in ("metal", "gles", "vulkan", "d3d12"):
        if not counts["adapter", backend]:
            errors.append(f"adapter/{backend}: no shader sources found")
    if errors:
        print("\n".join(errors), file=sys.stderr)
        return 1
    for (module, backend), count in sorted(counts.items()):
        print(f"{module}/{backend}: {count} shader files")
    return 0


if __name__ == "__main__":
    sys.exit(check())
