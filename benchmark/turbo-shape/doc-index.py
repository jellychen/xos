"""Read C++ declarations, documentation and resolved calls with the local Clang C API."""

import argparse
from concurrent.futures import ProcessPoolExecutor
from ctypes import (CDLL, CFUNCTYPE, POINTER, Structure, byref, c_char_p, c_int, c_uint,
                    c_void_p)
from functools import lru_cache
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile

TESTS = Path(__file__).resolve().parent
ROOT = TESTS.parents[1] / "components/turbo-shape"
NAMES = re.findall(r"^\s+(\w+)\s+= (?:true|false),", (ROOT / "xmake.config.lua").read_text().split(
    "TURBO_SHAPE_OPTIONS")[0], re.MULTILINE)
MODULES = ["unfold" if name == "uv_unfold" else name for name in NAMES if name != "modifier"]


class Cursor(Structure):
    _fields_ = [("kind", c_int), ("aux", c_int), ("data", c_void_p * 3)]


class Location(Structure):
    _fields_ = [("data", c_void_p * 2), ("offset", c_uint)]


class Extent(Structure):
    _fields_ = [("data", c_void_p * 2), ("begin", c_uint), ("end", c_uint)]


class String(Structure):
    _fields_ = [("data", c_void_p), ("flags", c_uint)]


class Type(Structure):
    _fields_ = [("kind", c_int), ("data", c_void_p * 2)]


Visitor = CFUNCTYPE(c_uint, Cursor, Cursor, c_void_p)
FUNCTIONS = {8, 21, 24, 25, 26, 30}
RECORDS = {2, 3, 4, 5, 31, 32}
MEMBERS = {6, 7, 20, 36}
CONTAINERS = {22, 23, *RECORDS}
LIB = None
ARGS = None


def bind(library, flags):
    """Bind just the stable C interfaces used by this scanner, once per worker."""
    global LIB, ARGS
    LIB = CDLL(library)
    ARGS = [os.fsencode(flag) for flag in flags]

    def api(name, result, *arguments):
        method = getattr(LIB, "clang_" + name)
        method.restype = result
        method.argtypes = arguments
        setattr(LIB, name, method)

    api("createIndex", c_void_p, c_int, c_int)
    api("disposeIndex", None, c_void_p)
    api("parseTranslationUnit", c_void_p, c_void_p, c_char_p, POINTER(c_char_p), c_int,
        c_void_p, c_uint, c_uint)
    api("disposeTranslationUnit", None, c_void_p)
    api("getNumDiagnostics", c_uint, c_void_p)
    api("getDiagnostic", c_void_p, c_void_p, c_uint)
    api("getDiagnosticSeverity", c_int, c_void_p)
    api("formatDiagnostic", String, c_void_p, c_uint)
    api("disposeDiagnostic", None, c_void_p)
    api("getTranslationUnitCursor", Cursor, c_void_p)
    api("visitChildren", c_uint, Cursor, Visitor, c_void_p)
    api("getCursorLocation", Location, Cursor)
    api("getCursorExtent", Extent, Cursor)
    api("getRangeStart", Location, Extent)
    api("getRangeEnd", Location, Extent)
    api("getExpansionLocation", None, Location, POINTER(c_void_p), POINTER(c_uint),
        POINTER(c_uint), POINTER(c_uint))
    api("getFileName", String, c_void_p)
    api("getCString", c_char_p, String)
    api("disposeString", None, String)
    for name in ("getCursorUSR", "getCursorSpelling", "getCursorDisplayName",
                 "Cursor_getRawCommentText"):
        api(name, String, Cursor)
    for name in ("getCursorSemanticParent", "getCursorReferenced", "getSpecializedCursorTemplate"):
        api(name, Cursor, Cursor)
    api("getCXXAccessSpecifier", c_int, Cursor)
    api("isCursorDefinition", c_uint, Cursor)
    api("CXXMethod_isStatic", c_uint, Cursor)
    api("Cursor_getNumArguments", c_int, Cursor)
    api("Cursor_getArgument", Cursor, Cursor, c_uint)
    api("getCursorType", Type, Cursor)
    api("getTypeSpelling", String, Type)


def text(item):
    try:
        return (LIB.getCString(item) or b"").decode(errors="replace")
    finally:
        LIB.disposeString(item)


@lru_cache(maxsize=None)
def filename(file):
    return Path(text(LIB.getFileName(file))).resolve() if file else None


def loc(where):
    file, line, offset = c_void_p(), c_uint(), c_uint()
    LIB.getExpansionLocation(where, byref(file), byref(line), None, byref(offset))
    return filename(file.value), line.value, offset.value


def code(cursor):
    extent = LIB.getCursorExtent(cursor)
    path, first, offset = loc(LIB.getRangeStart(extent))
    end, last, limit = loc(LIB.getRangeEnd(extent))
    if not path or path != end or limit <= offset:
        return "", first, last
    return content(path)[offset:limit].decode(errors="replace"), first, last


@lru_cache(maxsize=256)
def content(path):
    return path.read_bytes()


def parents(cursor):
    names = []
    parent = LIB.getCursorSemanticParent(cursor)
    while parent.kind in CONTAINERS:
        name = text(LIB.getCursorSpelling(parent))
        names.append(name or "(anonymous)")
        parent = LIB.getCursorSemanticParent(parent)
    return list(reversed(names))


def params(cursor):
    args = []
    for index in range(LIB.Cursor_getNumArguments(cursor)):
        param = LIB.Cursor_getArgument(cursor, index)
        args.append((text(LIB.getCursorSpelling(param)),
                     text(LIB.getTypeSpelling(LIB.getCursorType(param)))))
    return args


def scan(job):
    """A project file owns its own declarations. Included declarations are scanned separately."""
    path, owned = job
    index = LIB.createIndex(1, 0)
    filename.cache_clear()
    unit = LIB.parseTranslationUnit(index, os.fsencode(path), (c_char_p * len(ARGS))(*ARGS),
                                    len(ARGS), None, 0, 0)
    if not unit:
        raise RuntimeError(f"Cannot parse {path}")
    errors, items, calls, failed = [], [], [], []
    try:
        for i in range(LIB.getNumDiagnostics(unit)):
            diag = LIB.getDiagnostic(unit, i)
            if LIB.getDiagnosticSeverity(diag) >= 3:
                errors.append(text(LIB.formatDiagnostic(diag, 3)))
            LIB.disposeDiagnostic(diag)

        @Visitor
        def collect(cursor, parent, data):
            try:
                kind = cursor.kind
                if kind not in CONTAINERS | FUNCTIONS | MEMBERS | {9, 103, 1, 601, 602, 603, 604}:
                    return 2 if kind >= 100 else 1
                file, line, _ = loc(LIB.getCursorLocation(cursor))
                if file not in owned:
                    return 1
                if kind in {22, 23, 1, 601, 602, 603, 604}:
                    return 2
                if kind == 103:
                    target = LIB.getCursorReferenced(cursor)
                    if target.kind not in FUNCTIONS:
                        return 2
                    source = loc(LIB.getCursorLocation(target))[0]
                    if not source or not source.is_relative_to(ROOT):
                        return 2
                    special = LIB.getSpecializedCursorTemplate(target)
                    uid = text(LIB.getCursorUSR(special if special.kind in FUNCTIONS else target))
                    expr, first, last = code(cursor)
                    if uid and expr and last - first < 10 and len(expr) <= 520:
                        calls.append((uid, str(file), first, last, expr, str(source),
                                      loc(LIB.getCursorLocation(target))[1]))
                    return 2
                if file.is_relative_to(TESTS):
                    return 2
                if kind == 9 and (parent.kind not in CONTAINERS or not text(
                        LIB.Cursor_getRawCommentText(cursor))):
                    return 2
                if kind in RECORDS and not LIB.isCursorDefinition(cursor):
                    return 1
                if parent.kind in FUNCTIONS and kind not in RECORDS:
                    return 2
                name = text(LIB.getCursorSpelling(cursor))
                uid = text(LIB.getCursorUSR(cursor))
                if not name or not uid:
                    return 2
                body, first, last = code(cursor)
                if not body:
                    return 2
                if kind in RECORDS:
                    body = body.split("{", 1)[0]
                items.append(dict(id=uid, path=file.relative_to(ROOT).as_posix(), line=line,
                                  first=first, last=last, kind=kind, name=name, scope=parents(cursor),
                                  comment=text(LIB.Cursor_getRawCommentText(cursor)), code=body,
                                  access=LIB.getCXXAccessSpecifier(cursor),
                                  static=bool(LIB.CXXMethod_isStatic(cursor)) if kind == 21 else False,
                                  args=params(cursor) if kind in FUNCTIONS else [],
                                  definition=bool(LIB.isCursorDefinition(cursor))))
                return 2
            except BaseException as exc:
                failed.append(str(exc))
                return 0

        LIB.visitChildren(LIB.getTranslationUnitCursor(unit), collect, None)
        if failed:
            raise RuntimeError(f"{path}: {failed}")
        return items, calls, errors
    finally:
        LIB.disposeTranslationUnit(unit)
        LIB.disposeIndex(index)


def toolchain(args):
    """Use the installed compiler's standard library and the same feature switches as xmake."""
    if sys.platform == "darwin":
        dev = Path(os.environ.get("DEVELOPER_DIR", "/Library/Developer/CommandLineTools"))
        if (dev / "Toolchains").is_dir():
            dev = dev / "Toolchains/XcodeDefault.xctoolchain"
        default = dev / "usr/lib/libclang.dylib"
        sdk = os.environ.get("SDKROOT") or subprocess.check_output(
            ["xcrun", "--show-sdk-path"], text=True).strip()
        flags = ["-isysroot", sdk, "-isystem", str(Path(sdk) / "usr/include/c++/v1")]
        resource = subprocess.check_output([dev / "usr/bin/clang++", "-print-resource-dir"],
                                           text=True).strip()
        flags += ["-resource-dir", resource]
    else:
        default, flags = "libclang.so", []
    includes = list(args.include)
    for package, pattern in [("glm", "g/glm/1.0.3/*/include"),
                             ("eigen", "e/eigen/3.4.0/*/include/eigen3")]:
        if not any((folder / ("glm/glm.hpp" if package == "glm" else "Eigen/Core")).exists()
                   for folder in includes):
            matches = sorted((Path.home() / ".xmake/packages").glob(pattern))
            if matches:
                includes.append(matches[0])
    for item in includes:
        flags.extend(["-isystem", str(item.resolve())])
    flags.extend(["-x", "c++", "-std=c++20", "-DNDEBUG", "-DGLM_ENABLE_EXPERIMENTAL",
                  "-ferror-limit=0", f"-I{ROOT}", f"-I{TESTS}", f"-I{ROOT.parents[1]}",
                  f'-DTS_SCRIPTER_TEST_PATH="{TESTS.as_posix()}/scripter-test.py"',
                  f'-DTS_SOLID_FIXTURES="{TESTS.as_posix()}/solid"',
                  '-DTS_SCRIPTER_TEST_MODULES="base"'])
    flags.extend(f"-DTS_HAS_{name.upper()}=1" for name in NAMES)
    return args.libclang or str(default), flags


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    parser.add_argument("-j", type=int, default=4)
    parser.add_argument("-I", dest="include", type=Path, action="append", default=[])
    parser.add_argument("--libclang")
    parser.add_argument("--only", nargs="+", type=Path)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="ts-doc-") as directory:
        jobs = []
        selected = [p.resolve() for p in args.only] if args.only else []
        jobs.extend((p, {p}) for p in selected if p.is_file())
        for module in MODULES:
            folder = ROOT / module
            if selected and folder not in selected:
                continue
            headers = sorted(folder.rglob("*.h"))
            # The two legacy UV filters each define an internal kScaleValue.
            # They are compiled in distinct translation units in the kernel.
            for header in list(headers):
                if header.name == "soup-uv-wireframe-duplicate-filter.h":
                    headers.remove(header)
                    jobs.append((header, {header}))
            group = Path(directory) / (module + ".cc")
            group.write_text("".join(f'#include <{f.relative_to(ROOT)}>\n' for f in headers))
            jobs.append((group, set(headers)))
        if not selected:
            for module in MODULES:
                jobs.extend((f, {f}) for f in sorted((ROOT / module).rglob("*.cc")))
            jobs.extend((f, {f}) for f in sorted(TESTS.glob("*.cc")))
        items, calls, errors = [], [], {}
        with ProcessPoolExecutor(max_workers=args.j, initializer=bind,
                                 initargs=toolchain(args)) as workers:
            for i, (job, result) in enumerate(zip(jobs, workers.map(scan, jobs), strict=True), 1):
                entries, examples, diagnostics = result
                if diagnostics:
                    errors[str(job[0])] = diagnostics
                    print(job[0].name, diagnostics[0], file=sys.stderr, flush=True)
                items.extend(entries)
                calls.extend(examples)
                if i % 50 == 0 or i == len(jobs):
                    print(f"{i}/{len(jobs)} units, {len(items)} declarations, {len(calls)} calls",
                          flush=True)
        args.output.write_text(json.dumps(dict(items=items, calls=calls, errors=errors, partial=bool(args.only)),
                                          ensure_ascii=False))
        return int(bool(errors))


if __name__ == "__main__":
    sys.exit(main())
