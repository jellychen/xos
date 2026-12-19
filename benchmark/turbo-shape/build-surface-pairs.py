"""Build independent Layer3D and Turbo Shape audit drivers for the same Surface operations."""

import argparse
from concurrent.futures import ThreadPoolExecutor
import csv
import os
from pathlib import Path
import re
import runpy
import subprocess
import tempfile


HERE = Path(__file__).resolve().parent
KERNEL = HERE.parents[1] / "components" / "turbo-shape"
ADAPT = runpy.run_path(str(HERE / "build-layer3d-operators.py"))["adapt"]
HEADERS = ("surface-sample.h", "surface-state.h", "surface-topology.h", "doctor-fixtures.h",
           "surface-operator-evidence.h")
MEMBERS = frozenset("""
    GetPosition SetPosition GetFace GetVertex GetEdge GetHalfedge VerticesCount HalfedgesCount
    FacesCount EdgesCount VerticesSize FacesSize EdgesSize IsManifold Vertices Edges Halfedges
    Faces Valence IsValid Available IsQuadMesh IsTriangleMesh Index NextHalfedge OppositeHalfedge
    FromVertexPosition ToVertexPosition AddVertex AddQuad AddTriangle AddFace FindHalfedge
    DeleteFace ToVertex GetVertexProperty GetFaceProperty GetEdgeProperty GetHalfedgeProperty
    MakeIndependent MirrorX MirrorY MirrorZ FillHoleAdvanced CenterSplitSlant
""".split())
GROUPS = {"FaceOps": "Faces", "EdgeOps": "Edges", "VertexOps": "Vertices",
          "DeformationOps": "Deformation", "UVOps": "UV", "ParameterizationOps": "Parameterization",
          "StatisticsOps": "Statistics", "MiscOps": "Misc"}
FLAGS = ("-std=c++20", "-O3", "-DNDEBUG", "-DGLM_ENABLE_EXPERIMENTAL", "-DTS_BENCH_PAIR=1")


def adapt_driver(source):
    """Translate only driver identifiers, keeping entry labels and the old implementation intact."""
    namespace = "using namespace XOS::TS::Surface;"
    aliases = ["namespace Math3D = DG::Common::Math3D;"]
    aliases.extend(f"namespace {key} = Operator_{name};" for key, name in GROUPS.items()
                   if key in source)
    text = ADAPT(source.replace(namespace, "\n".join([namespace, *aliases])), MEMBERS)
    return text.replace("context->faces()", "context->Faces()").replace("Norm(", "norm(")


def verify_declarations(solid):
    """Reject stale pairings or missed original overloads before measuring either implementation."""
    signatures = runpy.run_path(str(HERE / "operator-coverage.py"))["signatures"]
    old = {key: value for key, value in signatures(solid).items() if key[0] != "Soup"}
    new = {key: value for key, value in signatures(KERNEL).items() if key[0] != "Soup"}
    with (HERE / "surface-operator-report/operator-signatures.csv").open() as stream:
        pairs = {(row["header"], row["entry"]): (row["legacy_header"], row["legacy_entry"])
                 for row in csv.DictReader(stream) if row["group"] != "Soup"}
    if not old.keys() <= new.keys() or pairs != {v: old.get(k, ("", "")) for k, v in new.items()}:
        raise ValueError("Recheck the public Surface signatures against the selected Layer3D tree")


def layer3d_sources(root):
    """Use the original Surface operator sources without any applications or test entry points."""
    solid = root / "core/solid"
    surface = solid / "surface"
    for path in sorted((surface / "operator").rglob("*.cc")):
        if not {"test", "deformation-restraint"}.intersection(path.relative_to(surface).parts):
            yield path
    for name in ("mesh", "mesh_break_through", "mesh_connected_faces_cluster", "mesh_normal",
                 "inspector_troubleshoot", "recycler", "recycler_local_arena", "utilities",
                 "bean/status", "embedded/shapes"):
        yield surface / (name + ".cc")
    for name in ("fairing", "hole_filling", "laplace", "misc", "normals", "numerics",
                 "parameterization", "smoothing", "subdivision", "triangularization"):
        yield surface / "algorithms" / (name + ".cc")
    for name in ("convert/soup_to_mesh.cc", "convex/qhull.cc", "convex/quickhull/QuickHull.cpp",
                 "soup/soup.cc", "soup/soup_face_iterator.cc"):
        yield solid / name
    yield root / "common/misc/sparse_mask.cc"
    for name in ("aabb/box", "accumulate_normal", "intersect", "line", "line_segment",
                 "line_segment_path", "line_segment_sequence", "plane", "ray"):
        yield root / "common/math-3d" / (name + ".cc")


def build_reference(args, workspace):
    """Compile original source files directly. All old dependencies stay in the reference program."""
    root = args.layer3d.resolve()
    verify_declarations(root / "core/solid")
    flags = [*FLAGS, "-DTS_BENCH_LEGACY=1", "-DLAYER3D_NO_THREADS=1", "-DFMT_HEADER_ONLY"]
    for inc in ("dependence/proj/boost_1_86_0", "core/solid", ".", "core", "3rd/misc/fmt/include",
                "3rd/math/glm", "3rd/math/eigen-3.4.0", "3rd/misc/earcut/include",
                "3rd/math/libigl/include", "/opt/homebrew/include"):
        flags.append("-I" + str(root / inc))
    for name in HEADERS:
        (workspace / name).write_text(ADAPT((HERE / name).read_text()))

    def compile_unit(path):
        target = workspace / ("_".join(path.relative_to(root).parts) + ".o")
        subprocess.run([args.cxx, *flags, "-c", path, "-o", target], check=True)
        return target

    with ThreadPoolExecutor(max_workers=args.j) as pool:
        objects = list(pool.map(compile_unit, layer3d_sources(root)))
    archive = workspace / "layer3d.a"
    subprocess.run(["ar", "rcs", archive, *sorted(objects)], check=True)
    for driver in ("audit", "scale", "offset", "cow"):
        source = workspace / f"surface-operator-{driver}.cc"
        source.write_text(adapt_driver((HERE / source.name).read_text()))
        subprocess.run([args.cxx, *flags, source, archive, "-Wl,-dead_strip",
                        "-o", args.output / f"layer3d-{driver}"], check=True)
    if args.ring:
        build_ring(args, flags, workspace, [archive, "-Wl,-dead_strip"], "layer3d")
    if args.history:
        build_history_cost(args, flags, workspace, [archive, "-Wl,-dead_strip"], "layer3d")
    if args.allocations:
        build_allocations(args, flags, workspace / "surface-operator-audit.cc",
                          [archive, "-Wl,-dead_strip"], "layer3d")
    print(f"Compiled {len(objects)} original units and four isolated drivers", flush=True)


def build_history_cost(args, flags, workspace, libraries, build):
    """Use identical bounded caller queues and keep the native API in a separate run."""
    source = workspace / "surface-history-cost.cc"
    if build == "layer3d":
        source.write_text(adapt_driver((HERE / source.name).read_text()))
    subprocess.run([args.cxx, *flags, source, *libraries,
                    "-o", args.output / f"{build}-history-cost"], check=True)


def build_ring(args, flags, workspace, libraries, build):
    """Use separate timing and ordinary allocation executables on the same torus strips."""
    source = workspace / "surface-operator-ring.cc"
    if build == "layer3d":
        source.write_text(adapt_driver((HERE / source.name).read_text()))
    for suffix, extra in (("", []), ("-alloc", ["-DTS_BENCH_COUNT_ALLOCATIONS=1"])):
        subprocess.run([args.cxx, *flags, *extra, "-iquote", HERE, source, *libraries,
                        "-o", args.output / (build + "-ring" + suffix)], check=True)


def build_allocations(args, flags, source, libraries, build):
    """Build an extra executable whose clock readings never enter the performance tables."""
    text = source.read_text()
    drag = source.parent / "surface-operator-drag.cc"
    if build == "layer3d":
        drag.write_text(adapt_driver((HERE / drag.name).read_text()))
    for suffix, extra in (("", []), ("-alloc", ["-DTS_BENCH_COUNT_ALLOCATIONS=1"])):
        subprocess.run([args.cxx, *flags, *extra, "-iquote", HERE, drag, *libraries,
                        "-o", args.output / f"{build}-drag{suffix}"], check=True)
    anchor = "        const auto start = Clock::now();"
    if text.count(anchor) != 1:
        raise ValueError("Expected a single start of the timed audit interval")
    with tempfile.TemporaryDirectory(prefix="surface-allocations-") as temp:
        driver = Path(temp) / source.name
        probe = "        const AllocationProbe allocations(name, Batch);\n"
        driver.write_text('#include "surface-operator-allocations.h"\n' +
                          text.replace(anchor, probe + anchor))
        subprocess.run([args.cxx, *flags, "-iquote", source.parent, "-iquote", HERE,
                        driver, *libraries, "-o", args.output / f"{build}-alloc"], check=True)


def build_current(args, build, libraries):
    """Link the matching drivers to release archives built with the chosen parallel switch."""
    flags = [*FLAGS, f"-I{KERNEL}", f"-I{HERE}"]
    settings = (KERNEL / "xmake.config.lua").read_text().split("TURBO_SHAPE_OPTIONS")[0]
    flags.extend(f"-DTS_HAS_{name.upper()}=1"
                 for name in re.findall(r"^\s+(\w+)\s+= true,", settings, re.MULTILINE))
    for inc in args.includes:
        flags.extend(["-isystem", str(inc.resolve())])
    if build == "serial":
        flags.extend(["-DTS_SERIAL=1", "-DEIGEN_DONT_PARALLELIZE=1"])
    for driver in ("audit", "scale", "offset", "cow"):
        subprocess.run([args.cxx, *flags, HERE / f"surface-operator-{driver}.cc",
                        libraries / "libturbo-shape.a", libraries / "libts-uv-unfold.a",
                        "-o", args.output / f"{build}-{driver}"], check=True)
    if args.ring and build == "serial":
        build_ring(args, flags, HERE,
                   [libraries / "libturbo-shape.a", libraries / "libts-uv-unfold.a"], build)
    if args.history:
        build_history_cost(args, flags, HERE,
                           [libraries / "libturbo-shape.a", libraries / "libts-uv-unfold.a"], build)
        for driver in ("scale", "drag"):
            subprocess.run([args.cxx, *flags, "-DTS_BENCH_HISTORY=1",
                            HERE / f"surface-operator-{driver}.cc",
                            libraries / "libturbo-shape.a", libraries / "libts-uv-unfold.a",
                            "-o", args.output / f"{build}-history-{driver}"], check=True)
    if args.allocations and build == "serial":
        build_allocations(args, flags, HERE / "surface-operator-audit.cc",
                          [libraries / "libturbo-shape.a", libraries / "libts-uv-unfold.a"], build)


def main():
    """Build either side independently, or both for a complete comparison."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    parser.add_argument("--layer3d", type=Path, help="Original directory containing core/solid")
    parser.add_argument("--serial", type=Path, help="Current serial Release archive directory")
    parser.add_argument("--parallel", type=Path, help="Current parallel Release archive directory")
    parser.add_argument("-I", dest="includes", action="append", type=Path, default=[])
    parser.add_argument("--allocations", action="store_true",
                        help="Build additional serial audit drivers for allocation counts")
    parser.add_argument("--ring", action="store_true",
                        help="Build the fixed-size ring timing and allocation drivers")
    parser.add_argument("--history", action="store_true",
                        help="Build isolated COW rollback drivers with tagged attributes")
    parser.add_argument("--cxx", default=os.getenv("CXX", "clang++"))
    parser.add_argument("-j", type=int, default=6)
    args = parser.parse_args()
    if not any((args.layer3d, args.serial, args.parallel)) or args.j <= 0:
        parser.error("Supply at least one kernel and a positive job count")
    args.output.mkdir(exist_ok=True, parents=True)
    if args.layer3d:
        with tempfile.TemporaryDirectory(prefix="surface-reference-") as temp:
            build_reference(args, Path(temp))
    for build in ("serial", "parallel"):
        if libraries := getattr(args, build):
            build_current(args, build, libraries)


if __name__ == "__main__":
    main()
