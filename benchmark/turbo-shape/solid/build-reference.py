"""Build the two upstream oracles out of tree without adding library dependencies to Solid."""

import argparse
from concurrent.futures import ThreadPoolExecutor
import json
import os
from pathlib import Path
import subprocess
import tempfile


HERE = Path(__file__).resolve().parent


def trim_regression(root, output):
    """Compile the pinned STEP test fitter out of tree using its two public evaluators."""
    tests = (root / "crates/solidcore-step/src/topology_tests.rs").read_text()
    start = tests.index("struct Fitted;")
    code = tests[start:tests.index("\n}\n", start) + 2]
    # The private STEP wrappers convert records then call the same kernel evaluators.
    for kind, arg in [("surface", "face.nurbs.unwrap_or(face.surface)"),
                      ("curve", "e.nurbs.unwrap_or(e.curve)")]:
        if code.count(arg) != 1:
            raise ValueError("Review upstream Fitted evaluator")
        code = code.replace(arg, f"&solidcore_convert::{kind}({arg}).map_err(|e| e.to_string())?")
    path = output / "step-fitter.rs"
    path.write_text(code + "\n")
    return path


def topology_reference(root, output):
    """Compile the original numbering walk, excluding unrelated backend traits and error conversion."""
    api = root.parent / 'crates/kernel-api/src'
    held = (api/'held.rs').read_text()
    source = (api/'topology.rs').read_text()
    def declaration(text, start):
        return text.rindex('#[derive', 0, text.index(start))
    pieces = ['use std::collections::HashMap;','use solidcore_record::brep::{self,Brep};',
              held[declaration(held,'pub struct HeldTopology'):held.index('\n}',held.index('pub struct HeldEdge'))+2],
              source[declaration(source,'pub struct TopologyError'):source.index('impl From<TopologyError>')],
              source[declaration(source,'pub struct Topology {'):source.index('#[cfg(test)]', source.index('fn unique<'))]]
    path = output/'canonical.rs'
    path.write_text('\n'.join(pieces)+'\n')
    return path


def offset_reference(root, output):
    """Compile the pinned wall offset implementation with its original geometry dependencies."""
    source = (root.parent / "crates/kernel-solidcore/src/build.rs").read_text()
    start = source.index("pub fn offset_loop(")
    end = source.index("const MEET_SAMPLES: usize = 48;", start) + len("const MEET_SAMPLES: usize = 48;")
    path = output / "wall-offset.rs"
    path.write_text(source[start:end] + "\n")
    return path


def build_rust(root, output, offline):
    """Resolve the actual release artifacts from Cargo, including dependency build directories."""
    command = ["cargo", "build", "--release", "--locked", "--target-dir", output / "target",
               "-p", "solidcore-step", "-p", "solidcore-step-export", "-p", "solidcore-nurbs", "-p", "solidcore-tess", "--message-format=json"]
    if offline:
        command.append("--offline")
    log = subprocess.check_output(command, cwd=root, text=True)
    paths = set()
    crates = {}
    for line in log.splitlines():
        message = json.loads(line)
        if message["reason"] != "compiler-artifact":
            continue
        for path in map(Path, message["filenames"]):
            if path.suffix in (".rlib", ".so", ".dylib", ".dll"):
                paths.add(path.parent)
            if path.suffix == ".rlib":
                crates[message["target"]["name"]] = path

    flags = ["rustc", "--edition", "2021", "-C", "opt-level=3"]
    for directory in sorted(paths):
        flags.extend(("-L", f"dependency={directory}"))
    subprocess.run([*flags, "--extern", f"solidcore_kernel={crates['solidcore_kernel']}",
                    HERE / "plane-reference.rs", "-o", output / "plane-reference"], check=True)
    subprocess.run([*flags, "--extern", f"solidcore_ops={crates['solidcore_ops']}",
                    "--extern", f"solidcore_kernel={crates['solidcore_kernel']}",
                    "--extern", f"solidcore_record={crates['solidcore_record']}",
                    "--extern", f"cad_geom={crates['cad_geom']}",
                    HERE / "levels-reference.rs", "-o", output / "levels-reference"], check=True)
    subprocess.run([*flags, "--extern", f"solidcore_ops={crates['solidcore_ops']}",
                    "--extern", f"solidcore_kernel={crates['solidcore_kernel']}",
                    "--extern", f"solidcore_record={crates['solidcore_record']}",
                    "--extern", f"cad_geom={crates['cad_geom']}",
                    HERE / "axis-reference.rs", "-o", output / "axis-reference"], check=True)
    subprocess.run([*flags, "--extern", f"solidcore_ops={crates['solidcore_ops']}",
                    "--extern", f"solidcore_kernel={crates['solidcore_kernel']}",
                    "--extern", f"solidcore_record={crates['solidcore_record']}",
                    HERE / "records-reference.rs", "-o", output / "records-reference"], check=True)
    subprocess.run([*flags, "--extern", f"solidcore_ops={crates['solidcore_ops']}",
                    "--extern", f"solidcore_record={crates['solidcore_record']}",
                    HERE / "dxf-reference.rs", "-o", output / "dxf-reference"], check=True)
    subprocess.run([*flags, "--extern", f"solidcore_ops={crates['solidcore_ops']}",
                    "--extern", f"solidcore_kernel={crates['solidcore_kernel']}",
                    "--extern", f"solidcore_record={crates['solidcore_record']}",
                    HERE / "nets-reference.rs", "-o", output / "nets-reference"], check=True)
    subprocess.run([*flags, "--extern", f"solidcore_ops={crates['solidcore_ops']}",
                    "--extern", f"solidcore_kernel={crates['solidcore_kernel']}",
                    "--extern", f"solidcore_record={crates['solidcore_record']}",
                    HERE / "balls-reference.rs", "-o", output / "balls-reference"], check=True)
    subprocess.run([*flags, "--extern", f"solidcore_ops={crates['solidcore_ops']}",
                    "--extern", f"solidcore_kernel={crates['solidcore_kernel']}",
                    "--extern", f"solidcore_record={crates['solidcore_record']}",
                    HERE / "planar-reference.rs", "-o", output / "planar-reference"], check=True)
    subprocess.run([*flags, "--extern", f"solidcore_ops={crates['solidcore_ops']}",
                    "--extern", f"solidcore_kernel={crates['solidcore_kernel']}",
                    "--extern", f"solidcore_record={crates['solidcore_record']}",
                    HERE / "refit-reference.rs", "-o", output / "refit-reference"], check=True)
    subprocess.run([*flags, "--extern", f"solidcore_ops={crates['solidcore_ops']}",
                    "--extern", f"solidcore_step={crates['solidcore_step']}",
                    HERE / "crossing-reference.rs", "-o", output / "crossing-reference"], check=True)
    subprocess.run([*flags, "--extern", f"solidcore_ops={crates['solidcore_ops']}",
                    "--extern", f"solidcore_step={crates['solidcore_step']}",
                    HERE / "edit-reference.rs", "-o", output / "edit-reference"], check=True)
    region_flags = ["rustc", "--edition", "2024", *flags[3:]]
    subprocess.run([*region_flags, "--extern", f"solidcore_ops={crates['solidcore_ops']}",
                    "--extern", f"solidcore_kernel={crates['solidcore_kernel']}",
                    "--extern", f"solidcore_record={crates['solidcore_record']}",
                    "--extern", f"cad_geom={crates['cad_geom']}",
                    HERE / "regions-reference.rs", "-o", output / "regions-reference"], check=True,
                   env={**os.environ, "TS_WALL_OFFSET": str(offset_reference(root, output))})
    subprocess.run([*flags, "--extern", f"solidcore_kernel={crates['solidcore_kernel']}",
                    HERE / "closest-reference.rs", "-o", output / "closest-reference"], check=True)
    subprocess.run([*flags, "--extern", f"solidcore_kernel={crates['solidcore_kernel']}",
                    HERE / "point-set-reference.rs", "-o", output / "point-set-reference"], check=True)
    subprocess.run([*flags, "--extern", f"solidcore_step={crates['solidcore_step']}",
                    HERE / "step-reference.rs", "-o", output / "step-reference"], check=True)
    subprocess.run([*flags, "--extern", f"solidcore_kernel={crates['solidcore_kernel']}",
                    "--extern", f"solidcore_sweep={crates['solidcore_sweep']}",
                    "--extern", f"solidcore_step={crates['solidcore_step']}",
                    "--extern", f"solidcore_step_export={crates['solidcore_step_export']}",
                    "--extern", f"solidcore_ops={crates['solidcore_ops']}",
                    "--extern", f"solidcore_record={crates['solidcore_record']}",
                    "--extern", f"solidcore_tess={crates['solidcore_tess']}",
                    "--extern", f"serde_json={crates['serde_json']}",
                    "--extern", f"solidcore_convert={crates['solidcore_convert']}",
                    HERE / "body-reference.rs", "-o", output / "body-reference"],
                   env={**os.environ, "TS_TEST_FITTER": str(trim_regression(root, output))},
                   check=True)
    subprocess.run([*flags, "--extern", f"solidcore_ops={crates['solidcore_ops']}",
                    "--extern", f"solidcore_record={crates['solidcore_record']}",
                    HERE / "fit-time.rs", "-o", output / "fit-reference"], check=True)
    subprocess.run([*flags, "--extern", f"solidcore_ops={crates['solidcore_ops']}",
                    "--extern", f"cad_geom={crates['cad_geom']}",
                    HERE / "wire-reference.rs", "-o", output / "wire-reference"], check=True)
    for name in ("pick-reference", "round-reference", "piece-reference"):
        subprocess.run([*flags, "--extern", f"solidcore_ops={crates['solidcore_ops']}",
                        "--extern", f"solidcore_kernel={crates['solidcore_kernel']}",
                        "--extern", f"solidcore_record={crates['solidcore_record']}",
                        HERE / f"{name}.rs", "-o", output / name], check=True)
    subprocess.run([*flags, "--extern", f"solidcore_ops={crates['solidcore_ops']}",
                    "--extern", f"solidcore_kernel={crates['solidcore_kernel']}",
                    "--extern", f"solidcore_record={crates['solidcore_record']}",
                    HERE / "flush-reference.rs", "-o", output / "flush-reference"], check=True)
    for name in ("solidcore_nurbs", "solidcore_tess", "solidcore_record", "rayon", "serde_json"):
        flags.extend(("--extern", f"{name}={crates[name]}"))
    subprocess.run([*flags, "--extern", f"solidcore_ops={crates['solidcore_ops']}",
                    HERE / "cubic-reference.rs", "-o", output / "cubic-reference"], check=True)
    subprocess.run([*flags, "--extern", f"thiserror={crates['thiserror']}",
                    HERE / "topology-reference.rs", "-o", output / "topology-reference"],
                   env={**os.environ, "TS_TOPOLOGY_REFERENCE": str(topology_reference(root, output))},
                   check=True)
    subprocess.run([*flags, HERE / "contacts-reference.rs", "-o", output / "contacts-reference"],
                   check=True)
    subprocess.run([*flags, HERE / "reference.rs", "-o", output / "rust"], check=True)


def build_end_fit(root, output, library, scratch, cxx):
    """Compile only the optional tangent wrapper, leaving unrelated unused code disabled."""
    source = (root/'src/NL_CrvFit.cpp').read_text()
    begin = source.index('NL_FLAG N_FitCrvTangents(')
    end = source.index('#endif // NLIB_UNUSED', begin)
    wrapper = scratch/'tangents.cpp'
    wrapper.write_text('#include <StdAfx.h>\n#include <nurbs.h>\n#include <NL_Globals.h>\n' +
                       source[begin:end])
    subprocess.run([*cxx, "-DTS_REFERENCE_SMLIB", wrapper, HERE.parent/"solid-end-fit-compare.cc",
                    library, "-o", output/"smlib-end-fit"], check=True)


def build_smlib(root, output, jobs):
    """Compile the pinned SMLib only, with no USD, OCCT or TBB runtime."""
    sources = sorted((root / "src").glob("*.cpp"))
    if not sources or not (root / "inc/nurbs.h").exists():
        raise ValueError(f"Missing SMLib sources under {root}")
    cxx = [os.environ.get("CXX", "clang++"), "-std=c++20", "-O3", "-DNDEBUG",
           "-ffp-contract=off", "-I", root / "inc", "-w"]
    with tempfile.TemporaryDirectory(dir=output) as tmp:
        def compile_one(source):
            obj = Path(tmp) / (source.stem + ".o")
            subprocess.run([*cxx, "-c", source, "-o", obj], check=True)
            return obj

        with ThreadPoolExecutor(max_workers=jobs) as pool:
            objects = list(pool.map(compile_one, sources))
        library = Path(tmp) / "libSMLib.a"
        subprocess.run(["ar", "rcs", library, *objects], check=True)
        subprocess.run([*cxx, "-DTS_REFERENCE_SMLIB", HERE.parent / "solid-compare.cc",
                        library, "-o", output / "smlib"], check=True)
        subprocess.run([*cxx, "-DTS_REFERENCE_SMLIB", HERE.parent / "solid-curve-compare.cc",
                        library, "-o", output / "smlib-curves"], check=True)
        subprocess.run([*cxx, "-DTS_REFERENCE_SMLIB", HERE.parent / "solid-cubic-compare.cc",
                        library, "-o", output / "smlib-cubic"], check=True)
        subprocess.run([*cxx, "-DTS_REFERENCE_SMLIB", HERE.parent / "solid-edge-compare.cc",
                        library, "-o", output / "smlib-edges"], check=True)
        subprocess.run([*cxx, "-DTS_REFERENCE_SMLIB", HERE.parent / "solid-plane-compare.cc",
                        library, "-o", output / "smlib-planes"], check=True)
        subprocess.run([*cxx, "-DTS_REFERENCE_SMLIB", HERE.parent / "solid-closest-compare.cc",
                        library, "-o", output / "smlib-closest"], check=True)
        subprocess.run([*cxx, "-DTS_REFERENCE_SMLIB", HERE.parent / "solid-point-set-compare.cc",
                        library, "-o", output / "smlib-point-set"], check=True)
        subprocess.run([*cxx, "-DTS_REFERENCE_SMLIB", HERE.parent / "solid-division-test.cc",
                        library, "-o", output / "smlib-division"], check=True)
        subprocess.run([*cxx, "-DTS_REFERENCE_SMLIB", HERE.parent / "solid-system-test.cc",
                        library, "-o", output / "smlib-system"], check=True)
        subprocess.run([*cxx, "-DTS_REFERENCE_SMLIB", HERE.parent / "solid-ball-compare.cc",
                        library, "-o", output / "smlib-balls"], check=True)
        subprocess.run([*cxx, "-DTS_REFERENCE_SMLIB", HERE.parent / "solid-planar-compare.cc",
                        library, "-o", output / "smlib-planar"], check=True)
        subprocess.run([*cxx, "-DTS_REFERENCE_SMLIB", HERE.parent / "solid-axis-compare.cc",
                        library, "-o", output / "smlib-axis"], check=True)
        subprocess.run([*cxx, "-DTS_REFERENCE_SMLIB", HERE.parent / "solid-refit-compare.cc",
                        library, "-o", output / "smlib-refit"], check=True)
        subprocess.run([*cxx, "-DTS_REFERENCE_SMLIB", HERE.parent / "solid-net-compare.cc",
                        library, "-o", output / "smlib-nets"], check=True)
        subprocess.run([*cxx, "-DTS_REFERENCE_SMLIB", HERE.parent / "solid-record-compare.cc",
                        library, "-o", output / "smlib-records"], check=True)
        subprocess.run([*cxx, "-DTS_REFERENCE_SMLIB", HERE.parent / "solid-section-box-compare.cc",
                        library, "-o", output / "smlib-section-box"], check=True)
        subprocess.run([*cxx, "-DTS_REFERENCE_SMLIB", HERE.parent / "solid-level-compare.cc",
                        library, "-o", output / "smlib-levels"], check=True)
        subprocess.run([*cxx, "-DTS_REFERENCE_SMLIB", HERE.parent / "solid-property-compare.cc",
                        library, "-o", output / "smlib-properties"], check=True)
        subprocess.run([*cxx, "-DTS_REFERENCE_SMLIB", HERE.parent / "solid-length-compare.cc",
                        library, "-o", output / "smlib-lengths"], check=True)
        subprocess.run([*cxx, "-DTS_REFERENCE_SMLIB", HERE.parent / "solid-projection-compare.cc",
                        library, "-o", output / "smlib-projections"], check=True)
        subprocess.run([*cxx, "-DTS_REFERENCE_SMLIB", HERE.parent / "solid-interpolation-compare.cc",
                        library, "-o", output / "smlib-interpolation"], check=True)
        subprocess.run([*cxx, "-DTS_REFERENCE_SMLIB", HERE.parent / "solid-elevation-compare.cc",
                        library, "-o", output / "smlib-elevation"], check=True)
        build_end_fit(root, output, library, Path(tmp), cxx)
        # Only the constrained entry is guarded by NLIB_UNUSED in NL_CrvTool.
        # Discard unused functions so unrelated optional symbols are not required.
        knot_flags = (["-Wl,-dead_strip"] if os.uname().sysname == "Darwin"
                      else ["-ffunction-sections", "-Wl,--gc-sections"])
        subprocess.run([*cxx, "-DTS_REFERENCE_SMLIB", "-DNLIB_UNUSED=1", *knot_flags,
                        root / "src/NL_CrvTool.cpp", HERE.parent / "solid-knot-compare.cc",
                        library, "-o", output / "smlib-knots"], check=True)
        for name in ("smlib-band", "smlib-lines", "smlib-topology"):
            subprocess.run([*cxx, HERE / f"{name}.cc", library, "-o", output / name], check=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("solidcore", type=Path, help="SolidCraft solidcore directory")
    parser.add_argument("smlib", type=Path, help="USD BRep source/SMLib directory")
    parser.add_argument("output", type=Path, help="Scratch directory for both programs")
    parser.add_argument("--jobs", type=int, default=6)
    parser.add_argument("--offline", action="store_true", help="Use an existing Cargo cache")
    args = parser.parse_args()
    output = args.output.resolve()
    output.mkdir(parents=True, exist_ok=True)
    build_rust(args.solidcore.resolve(), output, args.offline)
    build_smlib(args.smlib.resolve(), output, args.jobs)


if __name__ == "__main__":
    main()
