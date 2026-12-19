"""Build independent Layer3D reference programs without modifying either kernel."""

import argparse
from concurrent.futures import ThreadPoolExecutor
import os
from pathlib import Path
import re
import subprocess
import tempfile


HERE = Path(__file__).resolve().parent
DRIVERS = ("surface-modifier-perf", "surface-modifier-corpus", "vertex-drag-compare")
UNCHANGED = {"MakeSnapshot", "Set", "Transform", "LaplaceSmoothing", "Smoothing",
             "VertexNormalOffset", "Cubization", "Sphericize", "Taper", "Contort"}
ACCESSORS = {"index": "idx", "get_position": "position", "get_face": "face",
             "get_halfedge": "halfedge", "mirror_x": "Mirror_X", "mirror_y": "Mirror_Y",
             "mirror_z": "Mirror_Z", "get_edge": "edge", "get_vertex": "vertex",
             "center_split_slant": "CenterSplit_Slant", "fill_hole_advanced": "FillHole_Advanced"}


def adapt(source, members=None):
    """Translate only fixture and driver call names in the temporary build directory."""
    def member(match):
        prefix, name = match.groups()
        if name in UNCHANGED or (members is not None and name not in members):
            return match[0]
        name = re.sub(r"([a-z])([A-Z])", r"\1_\2", name).lower()
        if name.endswith("_count"):
            name = "n_" + name[:-6]
        return prefix + ACCESSORS.get(name, name)

    source = source.replace("XOS::TS::Math3D", "DG::Common::Math3D")
    source = source.replace("XOS::TS::Surface", "DG::Components::Geo::Solid::Surface")
    source = source.replace("DeformationOps::", "Operator_Deformation::")
    source = source.replace("namespace XOS::TS::Test {",
                            "namespace XOS::TS::Test {\nnamespace Surface = DG::Components::Geo::Solid::Surface;")
    return re.sub(r"(\.|->)([A-Z][a-zA-Z0-9]*)(?=[(<])", member, source)


def sources(root):
    """Select the original translation units needed by these three drivers."""
    surface = root / "core/solid/surface"
    base = ("mesh", "mesh_normal", "recycler", "recycler_local_arena", "utilities",
            "bean/status", "embedded/shapes", "operator/vertex/op",
            "operator/vertex/op_expand_and_shrink", "operator/vertex/op_expand_and_shrink_context")
    yield from (surface / (name + ".cc") for name in base)
    for name in ("normals", "numerics", "laplace", "misc", "smoothing"):
        yield surface / "algorithms" / (name + ".cc")
    for name in ("aabb/box", "ray", "plane"):
        yield root / "common/math-3d" / (name + ".cc")
    folder = surface / "operator/deformation"
    for name in ("op", "op_mirror", "op_smoothing", "op_transform"):
        yield folder / (name + ".cc")
    for name in ("cubization", "sphericize", "taper", "contort", "laplace_smoothing",
                 "vertex_normal_offset"):
        yield folder / f"op_{name}.cc"
        yield folder / f"op_{name}_context.cc"


def main():
    """Compile the local reference on macOS. Only standalone programs survive the build."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", type=Path, help="Layer3D turbo-shape directory containing core/solid")
    parser.add_argument("output", type=Path)
    parser.add_argument("-j", type=int, default=4)
    args = parser.parse_args()
    root = args.root.resolve()
    units = list(sources(root))
    missing = [str(path) for path in units if not path.is_file()]
    if missing or args.j < 1:
        parser.error(f"Expected original sources and a positive job count. Missing {missing}")
    args.output.mkdir(exist_ok=True, parents=True)
    compiler = os.getenv("CXX", "clang++")
    flags = ["-std=c++20", "-O3", "-DNDEBUG", "-DGLM_ENABLE_EXPERIMENTAL",
             "-DTS_BENCH_LEGACY=1", "-DLAYER3D_NO_THREADS=1", "-DFMT_HEADER_ONLY"]
    for directory in ("core/solid", ".", "3rd/misc/fmt/include", "3rd/math/glm",
                      "3rd/math/eigen-3.4.0", "/opt/homebrew/include"):
        flags.append("-I" + str(root / directory))
    with tempfile.TemporaryDirectory(prefix="layer3d-reference-") as scratch:
        temp = Path(scratch)
        for file in ("surface-sample.h", "surface-state.h", "surface-topology.h",
                     "surface-modifier-perf.cc", "surface-modifier-corpus.cc"):
            (temp / file).write_text(adapt((HERE / file).read_text()))

        def compile_unit(item):
            index, path = item
            obj = temp / f"{index}.o"
            subprocess.run([compiler, *flags, "-c", path, "-o", obj], check=True)
            return obj

        with ThreadPoolExecutor(max_workers=args.j) as pool:
            objects = list(pool.map(compile_unit, enumerate(units)))
        for name in DRIVERS:
            source = (HERE if name == "vertex-drag-compare" else temp) / (name + ".cc")
            output = args.output / ("layer3d-" + name)
            subprocess.run([compiler, *flags, source, *objects, "-Wl,-dead_strip", "-o", output],
                           check=True)
            print(output, flush=True)


if __name__ == "__main__":
    main()
