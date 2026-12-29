#!/usr/bin/env python3
"""Check UI source conventions, including backends unavailable on this machine."""

import argparse
from collections import Counter
from pathlib import Path
import re
import subprocess
import sys


ROOT = Path(__file__).resolve().parents[2]
MODULE = ROOT / "components" / "ui"
BLOCK = re.compile(r"/\*.*?\*/", re.DOTALL)
TYPE = re.compile(
    r"^[ \t]*(struct|class)\s+(?:[\w:]+(?:<[^;{}]+>)?\s*(?:final\s*)?(?::[^;{]+)?)?\s*\{"
    r"|^[ \t]*(@interface|@protocol)\s+\w+[^;\n]*$",
    re.MULTILINE,
)


def check_source(path):
    """Check the public entry point and structural rules before invoking clang-format."""
    source = path.read_text(encoding="utf-8")
    header = BLOCK.match(source)
    if not header or f"@file {path.name}\n" not in header[0] or "@brief " not in header[0]:
        yield "missing or incorrect file documentation"
    if path.suffix == ".h":
        guard = re.search(r"^#ifndef ([A-Z0-9_]+)\s+#define \1\b", source, re.MULTILINE)
        if not guard or not re.search(r"^#endif\b[^\n]*\s*\Z", source, re.MULTILINE):
            yield "missing include guard"
    for comment in BLOCK.finditer(source):
        text = comment[0]
        if text.startswith("/**") and (
            not text.startswith("/**\n") or not re.search(r"\n *\*/$", text)
        ):
            yield f"line {source.count(chr(10), 0, comment.start()) + 1}: use multiline Doxygen"
    code = BLOCK.sub("", source)
    counts = Counter(kind or "interface" for kind, _ in TYPE.findall(code))
    for kind, count in counts.items():
        if count > 1:
            yield f"{count} {kind} definitions in one file"
    if path == MODULE / "ui.h":
        for line in code.splitlines():
            if line.strip() and not re.match(r"^#(?:include|ifndef|define|endif)\b", line):
                yield "ui.h must only aggregate public headers"
                break


def main():
    """Report structural issues even if the formatter is not installed."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--clang-format", default="clang-format", help="formatter executable")
    options = parser.parse_args()
    files = sorted(p for p in MODULE.rglob("*") if p.suffix in {".h", ".cc", ".mm"})
    failed = False
    for path in files:
        for diagnostic in check_source(path):
            print(f"{path.relative_to(ROOT)}: {diagnostic}", file=sys.stderr)
            failed = True
    # Bound the command line length even on Windows with a long checkout path.
    for start in range(0, len(files), 48):
        batch = [str(path.relative_to(ROOT)) for path in files[start:start + 48]]
        try:
            status = subprocess.run(
                [options.clang_format, "--dry-run", "--Werror", *batch], cwd=ROOT, check=False
            )
        except OSError as error:
            print(error, file=sys.stderr)
            return 1
        failed |= status.returncode != 0
    if not failed:
        print(f"UI structure and formatting passed for {len(files)} files")
    return int(failed)


if __name__ == "__main__":
    sys.exit(main())
