"""Build static opcode, host and optimizer tests for one Linux target with a supplied cross compiler."""

import argparse
from pathlib import Path
import subprocess

ROOT = Path(__file__).resolve().parents[2]
MODULE = ROOT / "components" / "asm"


def main():
    """Accept a target directory name and a compiler command after --."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("cpu", choices=sorted(
        folder.name for folder in (MODULE / "arch").iterdir()
        if (folder / "function.h").is_file()
    ))
    parser.add_argument("output", type=Path)
    parser.add_argument("compiler", nargs=argparse.REMAINDER)
    args = parser.parse_args()
    compiler = args.compiler
    if compiler[:1] == ["--"]:
        compiler = compiler[1:]
    if not compiler:
        parser.error("Pass a cross compiler command after --")
    args.output.mkdir(exist_ok=True, parents=True)
    sources = [MODULE / name for name in (
        "asm.cc", "compile.cc", "compiler.cc", "operation.cc", "platform.cc", "system-support.cc"
    )]
    sources.extend(sorted((MODULE / "opt").glob("*.cc")))
    command = [
        *compiler, "-std=c++20", "-O1", "-static", "-fno-exceptions",
        "-I", str(MODULE.parent), *map(str, sources),
    ]
    libs = [] if "zig" in Path(compiler[0]).name else ["-latomic"]
    for name, test, extra in [("full", "compiler.cc", []),
                              ("random", "optimization.cc", [MODULE / "translation.cc"]),
                              ("host", "host.cc", [MODULE / "translation.cc"])]:
        output = args.output / f"{name}-{args.cpu}"
        subprocess.run([*command, *extra, Path(__file__).with_name(test),
                        *libs, "-o", output], check=True)


if __name__ == "__main__":
    main()
