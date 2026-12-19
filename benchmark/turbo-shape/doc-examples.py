"""Build each maintained C++ example as an independent translation unit and run its checks."""

import argparse
from concurrent.futures import ThreadPoolExecutor
import os
from pathlib import Path
import re
import subprocess
import sysconfig
import tempfile

ROOT = Path(__file__).resolve().parents[2] / "components/turbo-shape"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("libraries", type=Path, help="Directory with both xmake static libraries")
    parser.add_argument("-I", type=Path, action="append", dest="includes", default=[])
    parser.add_argument("--serial", action="store_true")
    parser.add_argument("-j", type=int, default=3)
    options = parser.parse_args()
    libraries = [options.libraries.resolve() / f"lib{x}.a" for x in ("turbo-shape", "ts-uv-unfold")]
    compiler = os.getenv("CXX", "clang++")
    flags = [compiler, "-std=c++20", "-DNDEBUG", "-DGLM_ENABLE_EXPERIMENTAL", f"-I{ROOT}",
             f"-I{ROOT.parents[1]}"]
    for package in ("g/glm/1.0.3/*/include", "e/eigen/3.4.0/*/include/eigen3"):
        options.includes.extend(sorted((Path.home() / ".xmake/packages").glob(package))[:1])
    for folder in options.includes:
        flags += ["-isystem", str(folder.resolve())]
    if options.serial:
        flags += ["-DTS_SERIAL=1", "-DEIGEN_DONT_PARALLELIZE=1"]
    config = (ROOT / "xmake.config.lua").read_text().split("TURBO_SHAPE_OPTIONS")[0]
    names = re.findall(r"^\s+(\w+)\s+= (?:true|false),", config, re.MULTILINE)
    interpreter = options.libraries.resolve() / "libinterpreter-py.a"
    if not interpreter.is_file():
        names.remove("scripter")
    flags.extend(f"-DTS_HAS_{name.upper()}=1" for name in names)
    directory = ROOT / "doc"
    examples = sorted([*directory.rglob("start.md"), *directory.rglob("example-*.md")])
    if "scripter" not in names:
        examples = [page for page in examples if page.parent.name != "scripter"]
        print("Skipping optional Python example without a static interpreter-py build")
    missing = [name for name in names if not (ROOT / "doc" / {
        "modifier": "surface/modifier", "uv_unfold": "unfold"
    }.get(name, name) / "start.md").exists()]
    if not examples or missing:
        raise ValueError(f"Missing module examples: {missing}")

    with tempfile.TemporaryDirectory(prefix="ts-example-") as folder:
        def build(page):
            source, = re.findall(r"\x60{3}cpp\n(.*?)\x60{3}", page.read_text(), re.DOTALL)
            name, = re.findall(r"^bool (Example\w+)\(\)", source, re.MULTILINE)
            program = Path(folder) / page.relative_to(directory).with_suffix("")
            program.parent.mkdir(parents=True, exist_ok=True)
            code = source + f"\nint main() {{ return {name}() ? 0 : 1; }}\n"
            links = list(libraries)
            if page.parent.name == "scripter":
                lib = sysconfig.get_config_var("LIBDIR")
                version = sysconfig.get_config_var("VERSION")
                abi = sysconfig.get_config_var("ABIFLAGS") or ""
                links += [interpreter, f"-L{lib}", f"-lpython{version}{abi}", f"-Wl,-rpath,{lib}"]
            result = subprocess.run([*flags, "-x", "c++", "-", "-x", "none", *links,
                                     "-o", program], input=code, text=True,
                                    stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
            if result.returncode:
                return page, result.stdout
            result = subprocess.run([program], capture_output=True, text=True, timeout=30)
            return page, (f"exit {result.returncode}\n{result.stderr}" if result.returncode else "")

        failed = 0
        with ThreadPoolExecutor(max_workers=options.j) as pool:
            for path, error in pool.map(build, examples):
                print(path.relative_to(ROOT), error or "OK", flush=True)
                failed += bool(error)
        print(f"{len(examples) - failed}/{len(examples)} examples passed")
        return int(bool(failed))


if __name__ == "__main__":
    raise SystemExit(main())
