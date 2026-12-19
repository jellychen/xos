"""Build instrumented operators and record a distinct LLVM profile for each regression case."""

import argparse
from concurrent.futures import ThreadPoolExecutor
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys

TESTS = Path(__file__).resolve().parent
KERNEL = TESTS.parents[1] / "components" / "turbo-shape"
ROOTS = (KERNEL / "surface/operator", KERNEL / "soup/modifier")
MIRRORS = KERNEL / "surface/modifier"
SUPPORT = (
    KERNEL / "surface/algorithms/triangularization.cc", KERNEL / "soup/manifold.cc",
    MIRRORS / "symmetry.cc", *sorted(MIRRORS.glob("mirror*.cc")),
)
GROUPS = ("surface-operators-test", "operator-catalog-test")
SUITES = (
    "mirror-test", "mirror-editor-test", "mirror-operator-test", "mirror-sequence-test",
    "knife-plane-test", "knife-integrity-test", "knife-test", "operator-polygon-test",
    "operator-preview-test", "operator-drift-test",
    "surface-history-test", "operator-geometry-test", "surface-removal-test",
    "surface-bevel-test", "surface-operator-audit",
    "manifold-construction-test", "bevel-blender-test",
    "surface-smoothing-test", "surface-deformation-test", "surface-intersections-test",
    "symmetry-test", "solidify-test", "mesh-array-test", "soup-integrity-test",
    "modifier-stack-test", "bridge-loops-test", "shrink-wrap-test", "merge-test",
    "doctor-test", "crease-test", "face-offset-test", "surface-version-test",
    "boolean-generator-test", "boolean-generator-stress", "cube-edit", "storage-test",
)


def tool(name):
    """Prefer the toolchain selected for this build."""
    return shutil.which(name) or subprocess.check_output(["xcrun", "--find", name], text=True).strip()


def main():
    """Instrument complete translation units and collect only profiles created by this run."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path)
    parser.add_argument("libraries", type=Path, help="Full release build with both archives")
    parser.add_argument("-I", dest="includes", action="append", type=Path, required=True)
    parser.add_argument("-j", type=int, default=6)
    parser.add_argument("--serial", action="store_true")
    parser.add_argument("--extended", action="store_true")
    parser.add_argument("--legacy", type=Path, help="Audit against original core/solid headers")
    parser.add_argument("--require-100", action="store_true")
    args = parser.parse_args()
    if args.require_100 and not args.legacy:
        parser.error("--require-100 needs --legacy")
    work = args.directory.resolve()
    work.mkdir(parents=True, exist_ok=True)
    libs = [args.libraries.resolve() / f"lib{name}.a" for name in ("turbo-shape", "ts-uv-unfold")]
    sources = [*sorted(file for root in ROOTS for file in root.rglob("*.cc")), *SUPPORT]
    objects = [work / ("-".join(file.relative_to(KERNEL).parts) + ".o") for file in sources]
    components = re.findall(r"^\s+(\w+)\s+= true,", (KERNEL / "xmake.config.lua").read_text()
                            .split("TURBO_SHAPE_OPTIONS")[0], re.MULTILINE)
    compiler = tool("clang++")
    flags = ["-std=c++20", "-O1", "-DNDEBUG", "-DGLM_ENABLE_EXPERIMENTAL",
             "-fprofile-instr-generate", "-fcoverage-mapping", f"-I{KERNEL}", f"-I{TESTS}"]
    flags.extend(f"-DTS_HAS_{component.upper()}=1" for component in components)
    if args.serial:
        flags.extend(["-DTS_SERIAL=1", "-DEIGEN_DONT_PARALLELIZE=1"])
    for inc in args.includes:
        flags.extend(["-isystem", str(inc.resolve())])

    def compile_unit(pair):
        source, obj = pair
        subprocess.run([compiler, *flags, "-c", source, "-o", obj], cwd=work, check=True)

    def link(name):
        subprocess.run([compiler, *flags, TESTS / (name + ".cc"), *objects, *libs,
                        "-o", work / name], check=True, cwd=work)

    def run(case):
        name, *arguments = case
        output = work / (".".join(case) + ".profraw")
        subprocess.run([work / name, *arguments], check=True, cwd=work,
                       env={**os.environ, "LLVM_PROFILE_FILE": str(output)},
                       stdout=subprocess.DEVNULL)
        return output

    with ThreadPoolExecutor(max_workers=args.j) as pool:
        list(pool.map(compile_unit, zip(sources, objects, strict=True)))
    print(f"Instrumented {len(objects)} operator translation units", flush=True)
    programs = [*GROUPS, *SUITES]
    with ThreadPoolExecutor(max_workers=min(args.j, 4)) as pool:
        list(pool.map(link, programs))
    cases = [(name,) for name in SUITES]
    for name in GROUPS:
        listing = subprocess.check_output([work / name, "--list"], text=True, cwd=work,
                                          env={**os.environ, "LLVM_PROFILE_FILE": os.devnull})
        cases.extend((name, entry) for entry in listing.splitlines())
    if args.extended:
        cases.extend([("surface-bevel-test", "full"), ("operator-geometry-test", "100000"),
                      ("surface-removal-test", "--stress"),
                      ("surface-history-test", "1000"), ("mirror-operator-test", "--brute"),
                      ("mirror-sequence-test", "1000"),
                      ("mirror-editor-test", "--stress"), ("mirror-test", "--stress"),
                      ("knife-plane-test", "--stress"), ("knife-integrity-test", "--stress")])
    with ThreadPoolExecutor(max_workers=min(args.j, 4)) as pool:
        profiles = list(pool.map(run, cases))
    profile = work / "operators.profdata"
    subprocess.run([tool("llvm-profdata"), "merge", *profiles, "-o", profile], check=True)
    with (work / "counts.txt").open("w") as stream:
        subprocess.run([tool("llvm-profdata"), "show", "--all-functions", "--counts", profile],
                       stdout=stream, check=True)
    paths = [str(file) for root in ROOTS for file in sorted(root.rglob("*"))
             if file.suffix in (".cc", ".h")]
    paths.extend(map(str, SUPPORT))
    paths.extend(str(path) for pattern in ("mirror*.h", "symmetry*.h")
                 for path in sorted(MIRRORS.glob(pattern)))
    binaries = [f"-object={work/name}" for name in programs[1:]]
    # Serial export keeps LLVM's diagnostic stream deterministic across objects.
    inputs = ["--num-threads=1", f"-instr-profile={profile}", work / programs[0], *binaries, *paths]
    # LLVM emits zero-hash placeholders when only another binary uses an inline function.
    # Audit the hashes separately because some llvm-cov versions dump binary debug output.
    tool_path = tool("llvm-cov")
    check = subprocess.run([tool_path, "export", "-dump", *inputs], stdout=subprocess.DEVNULL,
                           stderr=subprocess.PIPE, text=True, check=True)
    (work / "diagnostics.log").write_text(check.stderr)
    mismatches = [line for line in check.stderr.splitlines() if line.startswith("hash-mismatch:")]
    if any(not line.endswith("with hash = 0x0") for line in mismatches):
        raise ValueError("Counter layout mismatch, see diagnostics.log")
    for method, filename in (("export", "coverage.json"), ("show", "listing.txt")):
        with (work / filename).open("w") as stream:
            result = subprocess.run([tool_path, method, *inputs], stdout=stream,
                                    stderr=subprocess.PIPE, text=True, check=True)
        (work / (method + ".log")).write_text(result.stderr)
        for line in result.stderr.splitlines():
            if line != f"warning: {len(mismatches)} functions have mismatched data":
                raise ValueError(line)
    (work / "profiles.txt").write_text("".join(f"{path.name}\n" for path in profiles))
    print(f"Recorded {len(profiles)} profiles from {len(programs)} test programs", flush=True)
    if args.legacy:
        subprocess.run([sys.executable, TESTS / "operator-coverage.py", work / "counts.txt",
                        work / "operator-coverage.csv", "--legacy", args.legacy, "--profiles", work,
                        *(["--require-100"] if args.require_100 else [])], check=True)


if __name__ == "__main__":
    main()
