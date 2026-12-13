"""Check MiniOS formatting and field documentation, including inactive target branches."""

from collections import Counter
from pathlib import Path
import os
import re
import subprocess
import sys


ROOT = Path(__file__).resolve().parents[2]
SOURCES = ("components/minios", "benchmark/minios")
RECORD = re.compile(
    r"^[ \t]*(?:typedef\s+)?(struct|class|union)\s+(?:alignas\([^)]*\)\s+)?"
    r"(?:\w+\s*)?(?:final\s*)?(?::[\w ,:<>]+)?\{", re.MULTILINE
)
TRIVIA = re.compile(
    r'//[^\n]*|/\*.*?\*/|"(?:\\.|[^"\\])*"|\'(?:\\.|[^\'\\])*\'|^[ \t]*#[^\n]*',
    re.MULTILINE | re.DOTALL,
)
BRIEF = re.compile(r"/\*\*\n(?:[ \t]*\*[^\n]*\n)*?[ \t]*\*/")
CALLBACK = re.compile(r"^[^()]+\(\s*\*\s*\w+\s*(?:\[[^]]*\])?\s*\)")
MULTIPLE = re.compile(r",\s*\**\s*\w+\s*(?:\[|;|,|=)")


def mask(match):
    """Retain source locations while excluding braces and semicolons inside literals."""
    return re.sub(r"[^\n]", " ", match[0])


def declarations(body):
    """Yield direct member declarations, leaving nested records to their own traversal."""
    depth = 0
    start = 0
    for token in re.finditer(r"[{};]|(?:public|private|protected)\s*:", body):
        if token[0] == "{":
            depth += 1
        elif token[0] == "}":
            if not depth:
                break
            depth -= 1
            if not depth and not body[token.end():].lstrip().startswith(";"):
                start = token.end()
        elif not depth:
            statement = body[start:token.end()].strip()
            if token[0] == ";" and statement and statement != ";":
                yield start + body[start:token.end()].index(statement), statement
            start = token.end()


def is_field(statement):
    """Include callback pointers, array bounds and static data, excluding methods."""
    text = re.sub(r"alignas\([^)]*\)|\[\[.*?\]\]", "", statement).strip()
    if re.match(r"(?:typedef|using|friend|static_assert|template)\b", text):
        return False
    if re.match(r"(?:union|enum|struct|class)\b[^;]*\{", text):
        return False
    if re.fullmatch(r"(?:struct|class|union)\s+\w+;", text):
        return False
    if CALLBACK.match(text):
        return True
    name = re.split(r"[\[={]", text, maxsplit=1)[0]
    return "operator" not in name and "(" not in name and bool(name.strip())


def check(path, errors):
    """Require a separate, nonempty Doxygen brief immediately before each field."""
    text = path.read_text(encoding="utf-8")
    code = TRIVIA.sub(mask, text)
    comments = {
        m.end() for m in BRIEF.finditer(text) if re.search(r"@brief[ \t]+[^\s*]", m[0])
    }
    header = text.partition("*/")[0]
    if "@file " + path.name not in header or "@brief " not in header:
        errors.append(f"{path}: missing file documentation")
    if re.search(r"\n\n\n|^ *(?:public|private|protected):\n[^\n]|^ *//|/\*[^\n]*\*/", text, re.M):
        errors.append(f"{path}: check blank lines and multiline comments")
    if path.suffix == ".h" and not re.search(r"^#ifndef (\w+)\n#define \1$", text, re.M):
        errors.append(f"{path}: missing matching include guard")
    if re.search(r"^namespace(?: [\w:]+)? \{\n[^\n]|^#include [^\n]+\n[^#\n]", text, re.M):
        errors.append(f"{path}: separate namespace and include groups with a blank line")
    if not text.endswith("\n") or text.endswith("\n\n"):
        errors.append(f"{path}: expected a single final newline")

    types = Counter()
    fields = 0
    for record in RECORD.finditer(code):
        types[record[1]] += 1
        for offset, statement in declarations(code[record.end():]):
            if not is_field(statement):
                continue
            fields += 1
            position = record.end() + offset
            line = text.count("\n", 0, position) + 1
            if len(text[:position].rstrip()) not in comments:
                errors.append(f"{path}:{line}: missing field @brief for {statement[:55]}")
            if MULTIPLE.search(statement.split("{")[0].split("(")[0].split("=")[0]):
                errors.append(f"{path}:{line}: declare fields separately")
    for kind in ("struct", "class"):
        if types[kind] > 1:
            errors.append(f"{path}: split {types[kind]} {kind} definitions")
    return fields


def main():
    """Use the repository formatter and scan all source files visible to ripgrep."""
    paths = subprocess.check_output(
        ["rg", "--files", "-0", *SOURCES, "-g", "*.h", "-g", "*.cc", "-g", "*.mm", "-g", "*.c"],
        cwd=ROOT,
    ).decode().strip("\0").split("\0")
    errors = []
    fields = sum(check(ROOT / name, errors) for name in sorted(paths))
    for error in errors:
        print(error, file=sys.stderr)
    result = subprocess.run(
        [os.environ.get("CLANG_FORMAT", "clang-format"), "--dry-run", "--Werror", *paths],
        cwd=ROOT,
    )
    if errors or result.returncode:
        return 1
    print(f"MiniOS style: {len(paths)} files, {fields} field declarations checked")
    return 0


if __name__ == "__main__":
    sys.exit(main())
