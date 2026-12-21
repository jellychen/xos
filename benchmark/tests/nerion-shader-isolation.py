"""Check that each Nerion backend owns its shader sources and generated code."""

from collections import defaultdict, deque
from pathlib import Path
import re
import sys


MODULE = "nerion-render" if sys.argv[1:] == ["--nerion-render"] else "nerion"
ROOT = Path(__file__).resolve().parents[2] / "components" / MODULE
STAGES = {".comp", ".cu", ".frag", ".glsl", ".hlsl", ".metal", ".spv", ".vert", ".wgsl"}
SOURCE = re.compile(
    r'R"(?:shader|glsl|metal|msl|hlsl|wgsl)\(|#version\s+[34]\d\d|'
    r'#include <metal_stdlib>|:\s*SV_(?:Target|Position)\b|gl_(?:Position|FragCoord)\b'
)
LITERAL = re.compile(r'\binline constexpr (?:char|auto) (\w+)(?:\[\])?\s*=\s*R"')
INCLUDE = re.compile(r'^\s*#\s*(?:include|import)\s+"([^"]+)"', re.MULTILINE)
RENDERERS = {"adapter": "tracer", "tracer": "adapter"}
FORWARD_FEATURE = re.compile(r"\bNXR_RENDER_HAS_(?:DAWN|METAL|GLES|VULKAN|D3D12|WEBGPU)\b")


def owner(path):
    """Return the module and backend for an implementation file, excluding public headers."""
    parts = path.parts
    if len(parts) >= 4 and parts[1] == "backend":
        return parts[0], parts[2]
    return None


def check_dependencies(includes):
    """Find the shortest path from each renderer or shared input layer to a foreign driver."""
    for layer in (*RENDERERS, "scene", "shader", "svm"):
        roots = [path for path in includes if path.parts[0] == layer]
        parents = dict.fromkeys(roots)
        pending = deque(roots)
        while pending:
            path = pending.popleft()
            for target in includes.get(path, ()):
                if target in parents:
                    continue
                parents[target] = path
                driver = target.parts[1:2] == ("backend",)
                frame = (target.as_posix() == "adapter/frame.h" or
                         target.parts[:2] in {("adapter", "pass"), ("postprocess", "pass")})
                if ((driver and target.parts[0] != layer) or (frame and layer != "adapter")):
                    chain = [target]
                    while parents[chain[-1]] is not None:
                        chain.append(parents[chain[-1]])
                    yield "unexpected rendering dependency: " + " -> ".join(map(str, reversed(chain)))
                else:
                    pending.append(target)


def check():
    """Reject misplaced code, cross-backend imports and colliding inline shader names."""
    errors = []
    symbols = defaultdict(set)
    counts = defaultdict(int)
    includes = defaultdict(list)
    for path in sorted(ROOT.rglob("*")):
        relative = path.relative_to(ROOT)
        if MODULE == "nerion-render" and path.name == "backend" and path.is_dir():
            if relative.parent.as_posix() not in RENDERERS:
                errors.append(f"{relative}: expected adapter/backend or tracer/backend")
        if not path.is_file():
            continue
        if "vendor" in relative.parts or "third_party" in relative.parts:
            continue
        backend = owner(relative)
        stage = path.suffix in STAGES or path.name.endswith("-spirv.h")
        if not stage and path.suffix not in {".cc", ".h", ".mm", ".py"}:
            continue
        text = "" if path.suffix == ".spv" else path.read_text()
        layer = relative.parts[0]
        if MODULE == "nerion-render":
            if layer == "tracer" and FORWARD_FEATURE.search(text):
                errors.append(f"{relative}: tracer depends on a raster feature")
            if layer == "adapter" and "NXR_RENDER_TRACER_HAS_" in text:
                errors.append(f"{relative}: raster depends on a tracer feature")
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
            if MODULE == "nerion-render":
                if dependency.is_file():
                    includes[relative].append(target)
                if backend and owner(target) and owner(target) != backend:
                    errors.append(f"{relative}: imports another backend through {target}")
                if RENDERERS.get(layer) == target.parts[0]:
                    errors.append(f"{relative}: imports the other renderer through {target}")
                if layer in {"scene", "svm"} and target.parts[0] == "tracer":
                    errors.append(f"{relative}: shared inputs depend on {target}")
            # Only public graph headers are shared. Their existence and contents
            # are still checked against the same missing-file and source rules.
            graph_api = (MODULE == "nerion-render" and target.parts[0] == "shader"
                         and len(target.parts) == 2 and target.suffix == ".h")
            if "shader" in target.parts and not graph_api and (not backend or owner(target) != backend):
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
    if MODULE == "nerion-render":
        errors.extend(check_dependencies(includes))
    for name, files in symbols.items():
        if len({owner(f) for f in files}) > 1:
            errors.append(f"{name}: exported by multiple backends {sorted(map(str, files))}")
    for backend in ("metal", "gles", "vulkan", "d3d12"):
        if not counts["adapter", backend]:
            errors.append(f"adapter/{backend}: no shader sources found")
    if MODULE == "nerion-render":
        for layer, driver in (("adapter", "webgpu"), ("tracer", "apple"), ("tracer", "vulkan"),
                              ("tracer", "windows"), ("tracer", "cuda"), ("tracer", "webassembly")):
            if not counts[layer, driver]:
                errors.append(f"{layer}/{driver}: no shader sources found")
    if errors:
        print("\n".join(errors), file=sys.stderr)
        return 1
    for (module, backend), count in sorted(counts.items()):
        print(f"{module}/{backend}: {count} shader files")
    return 0


if __name__ == "__main__":
    sys.exit(check())
