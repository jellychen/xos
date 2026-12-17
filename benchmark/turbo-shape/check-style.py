"""Check kernel layout, local include resolution, header guards and repository formatting."""

from pathlib import Path
import argparse
import re
import shutil
import subprocess
import sys

TESTS = Path(__file__).resolve().parent
KERNEL = TESTS.parents[1] / "components" / "turbo-shape"
INCLUDE = re.compile(r'^\s*#\s*include\s*([<"])([^>"]+)[>"]', re.MULTILINE)
NAME = re.compile(r"[a-z0-9]+(?:-[a-z0-9]+)*\.(?:cc|h)")


def sources(root):
    """Skip build products and xmake's private configuration."""
    for path in sorted(root.rglob("*")):
        if path.suffix not in (".h", ".cc"):
            continue
        if not any(part.startswith(".") or part == "build" for part in path.relative_to(root).parts):
            yield path


def check(path):
    """Return path-specific diagnostics without changing authored code."""
    root = TESTS if path.is_relative_to(TESTS) else KERNEL
    short = path.relative_to(root).as_posix()
    source = path.read_text()
    if not NAME.fullmatch(path.name):
        yield "expected a lowercase filename with hyphens"
    if not source.startswith(f"/**\n * @file {path.name}\n * @brief "):
        yield "missing file comment"
    if "\n\n\n" in source or "\t" in source or not source.endswith("\n"):
        yield "invalid blank lines, tabs or file ending"
    if path.suffix == ".h":
        prefix = "TS_TEST_" if root == TESTS else "TS_"
        guard = prefix + re.sub(r"[^A-Z0-9]", "_", short.upper())
        if f"\n#ifndef {guard}\n#define {guard}\n" not in source:
            yield f"expected header guard {guard}"
    for match in INCLUDE.finditer(source):
        delimiter, name = match.groups()
        parts = Path(name).parts
        if not parts or ".." in parts or Path(name).is_absolute():
            yield f"include outside kernel root: {name}"
        elif parts[0] in {"boost", "tbb", "vendor", "carve", "opensubdiv", "fcpw", "libqhull"}:
            yield f"external dependency: {name}"
        elif delimiter == '"':
            if (path.parent / name).is_file():
                continue
            target = KERNEL / name
            if not target.is_file():
                yield f"unresolved project header: {name}"
            elif target.is_relative_to(path.parent):
                yield f"use {target.relative_to(path.parent)} in this directory"
        elif root == KERNEL and (KERNEL / name).is_file():
            yield f"project include should use quotes: {name}"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--clang-format", type=Path, help="Use a specific clang-format executable")
    args = parser.parse_args()
    files = [*sources(KERNEL), *sources(TESTS)]
    errors = [f"{file}: {issue}" for file in files for issue in check(file)]
    if errors:
        print("\n".join(errors), file=sys.stderr)
        return 1
    formatter = args.clang_format or shutil.which("clang-format")
    if not formatter and shutil.which("xcrun"):
        formatter = subprocess.check_output(["xcrun", "--find", "clang-format"], text=True).strip()
    if not formatter:
        parser.error("clang-format is required for the formatting check")
    for start in range(0, len(files), 64):
        subprocess.run([formatter, "--dry-run", "--Werror", *files[start:start + 64]], check=True)
    print(f"Checked {len(files)} files for paths, include guards, file comments and formatting")
    return 0


if __name__ == "__main__":
    sys.exit(main())
