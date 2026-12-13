#!/usr/bin/env python3
"""Check Picasso file structure, block comments, and the repository formatter.

The lexical pass includes platform files that cannot be compiled on this host.
Use --kernel to also compile every private boolean and XPU core header in isolation and check
documentation tags and warnings on the implementation translation units.
"""

import argparse
import concurrent.futures
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys


ROOT = Path(__file__).resolve().parents[2]
MODULE = ROOT / "components" / "picasso"
KERNEL = MODULE / "geometry" / "boolean"
XPU_CORE = MODULE / "xpu" / "core"
BLOCK = re.compile(r"/\*.*?\*/", re.DOTALL)
TYPE = re.compile(
    r"^\s*(struct|class)\s+(?:\w+(?:::\w+)*\s*(?:final\s*)?(?::[^;{]+)?)?\s*\{"
    r"|^\s*(@interface|@protocol)\s+\w+[^;\n]*$",
    re.MULTILINE,
)


def check_source(path):
    """Check source text independently of platform SDK availability."""
    source = path.read_text(encoding="utf-8")
    errors = []
    header = BLOCK.match(source)
    if not header or "@file " + path.name not in header[0] or "@brief " not in header[0]:
        errors.append("missing file documentation")
    if path.suffix == ".h":
        guard = re.search(r"^#ifndef (\w+)\n#define \1$", source, re.MULTILINE)
        if not guard or not source.rstrip().endswith("#endif"):
            errors.append("missing matching header guard")
    counts = {"struct": 0, "class": 0, "interface": 0}
    for match in TYPE.finditer(BLOCK.sub("", source)):
        counts[match[1] or "interface"] += 1
    for kind, count in counts.items():
        if count > 1:
            errors.append(f"{count} {kind} definitions")
    for match in BLOCK.finditer(source):
        lines = match[0].splitlines()
        if lines[0] not in ("/**", "/*") or lines[-1].strip() != "*/":
            errors.append(f"line {source.count(chr(10), 0, match.start()) + 1} malformed block")
        elif any(not line.lstrip().startswith("*") for line in lines[1:-1]):
            errors.append(f"line {source.count(chr(10), 0, match.start()) + 1} missing block prefix")
        elif lines[0] == "/**" and "@brief " not in match[0]:
            errors.append(f"line {source.count(chr(10), 0, match.start()) + 1} missing @brief")
    return [f"{path.relative_to(ROOT)} {error}" for error in errors]


def tool(name):
    """Find a tool on PATH or in the selected Apple toolchain."""
    if executable := shutil.which(name):
        return executable
    if shutil.which("xcrun"):
        return subprocess.check_output(["xcrun", "--find", name], text=True).strip()
    raise FileNotFoundError(name)


def compile_kernel(command, path):
    """Apply the same strict C++20 checks to headers and implementation files."""
    return subprocess.run([*command, str(path)], cwd=ROOT, check=False).returncode


def main():
    """Return failure on any documentation, layout, format or compiler diagnostic."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--kernel", action="store_true", help="Check the standalone boolean and XPU core kernels")
    args = parser.parse_args()
    sources = sorted(p for p in MODULE.rglob("*") if p.suffix in {".cc", ".h", ".mm"})
    errors = [error for path in sources for error in check_source(path)]
    for error in errors:
        print(error, file=sys.stderr)
    result = subprocess.run(
        [tool("clang-format"), "--dry-run", "--Werror", *map(str, sources)], cwd=ROOT, check=False
    )
    print(f"files={len(sources)} structure_errors={len(errors)} format_exit={result.returncode}")
    failed = bool(errors or result.returncode)
    if args.kernel:
        command = [
            tool("clang++"), "-std=c++20", "-x", "c++", "-fsyntax-only", "-Wall", "-Wextra",
            "-pedantic", "-Wdocumentation", "-Werror", "-DXOS_PICASSO_BOOLEAN_CACHE",
        ]
        kernel = [p for p in sources if KERNEL in p.parents or XPU_CORE in p.parents]
        with concurrent.futures.ThreadPoolExecutor(max_workers=min(os.cpu_count() or 1, 8)) as pool:
            codes = list(pool.map(lambda path: compile_kernel(command, path), kernel))
        print(f"kernel_files={len(kernel)} compile_failures={sum(code != 0 for code in codes)}")
        failed |= any(codes)
    return int(failed)


if __name__ == "__main__":
    sys.exit(main())
