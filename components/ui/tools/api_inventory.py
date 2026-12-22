"""Read the Clang public declarations in the installed SDK, excluding implementation namespaces."""
from collections import Counter
import json
import os
from pathlib import Path
import shlex
import subprocess


def scan(node, scope, symbols):
    if node.get("isImplicit") or node.get("explicitlyDeleted"):
        return
    name = node.get("name")
    kind = node.get("kind")
    children = node.get("inner", ())
    if kind in ("FunctionTemplateDecl", "ClassTemplateDecl", "TypeAliasTemplateDecl"):
        for child in children:
            scan(child, scope, symbols)
        return
    if not name:
        return
    key = f"{scope}::{name}"
    if kind == "NamespaceDecl":
        if name != "Detail":
            for child in children:
                scan(child, key, symbols)
        return
    if kind == "CXXRecordDecl" and node.get("completeDefinition"):
        tag = node["tagUsed"]
        symbols.add((tag, key, ""))
        public = tag != "class"
        for child in children:
            if child.get("kind") == "AccessSpecDecl":
                public = child["access"] == "public"
            elif public:
                scan(child, key, symbols)
        return
    if kind == "EnumDecl":
        symbols.add(("enum", key, ", ".join(c["name"] for c in children if c["kind"] == "EnumConstantDecl")))
        return
    label = {"CXXMethodDecl": "method", "CXXConstructorDecl": "constructor", "FieldDecl": "field",
             "TypeAliasDecl": "alias", "FunctionDecl": "function", "VarDecl": "variable",
             "CXXConversionDecl": "conversion"}.get(kind)
    if label:
        specifiers = "static " if node.get("storageClass") == "static" else ""
        symbols.add((label, key, specifiers + node["type"]["qualType"]))


def decode(stream):
    # -ast-dump-filter writes one JSON object per matching namespace declaration.
    sections = {}
    block = []
    for line in stream:
        block.append(line)
        if line.rstrip() == "}":
            node = json.loads("".join(block))
            block.clear()
            if node.get("kind") != "NamespaceDecl" or node.get("name") != "UI":
                continue
            name = Path(node["loc"]["file"]).as_posix().rsplit("/include/ui/", 1)[-1]
            scan(node, "XOS", sections.setdefault(name, set()))
    if block or not any(key.endswith("element.h") and items for key, items in sections.items()):
        raise ValueError("Clang did not report the installed UI declarations")
    return {k: sorted(v, key=lambda s: (s[1], s[2])) for k, v in sorted(sections.items()) if v}


def write_index(catalog, share):
    counts = Counter(row[0] for items in catalog.values() for row in items)
    (share / "public-api.json").write_text(json.dumps(catalog, ensure_ascii=False, indent=2) + "\n",
                                           encoding="utf-8")
    with (share / "docs/public-api.md").open("w", encoding="utf-8") as doc:
        doc.write("# SDK 公开声明索引\n\n按已安装头文件列出本次配置下的声明。"
                  "模板约束、默认参数、继承成员和枚举数值请查对应头文件。\n")
        for header, entries in catalog.items():
            doc.write(f"\n## {header}\n\n")
            for kind, name, signature in entries:
                doc.write(f"- {kind}  `{name}`")
                if signature:
                    doc.write(f"  `{signature}`")
                doc.write("\n")
    return counts


def compiler_arguments(job):
    """Preserve compiler paths and quoted definitions in a CMake compile database."""
    if job.get("arguments"):
        return job["arguments"]
    command = job["command"]
    if os.name != "nt":
        return shlex.split(command)

    # POSIX escaping removes the directory separators in unquoted MSVC paths.
    import ctypes
    split = ctypes.windll.shell32.CommandLineToArgvW
    split.argtypes = [ctypes.c_wchar_p, ctypes.POINTER(ctypes.c_int)]
    split.restype = ctypes.POINTER(ctypes.c_wchar_p)
    release = ctypes.windll.kernel32.LocalFree
    release.argtypes = [ctypes.c_void_p]
    release.restype = ctypes.c_void_p
    count = ctypes.c_int()
    values = split(command.lstrip(), ctypes.byref(count))
    if not values:
        raise ctypes.WinError()
    try:
        return values[:count.value]
    finally:
        release(values)


def check_declarations(build, share, previous=None):
    database = Path(build) / "compile_commands.json"
    if not database.is_file():
        return None
    job = next(job for job in json.loads(database.read_text(encoding="utf-8"))
               if job["file"].endswith("all-headers.cc"))
    args = compiler_arguments(job)
    if Path(args[0]).name.lower() in ("cl.exe", "cl", "clang-cl.exe", "clang-cl"):
        return None
    if "clang" not in subprocess.check_output([args[0], "--version"], text=True).lower():
        return None
    flags = []
    it = iter(args)
    for flag in it:
        if flag == "-o":
            next(it)
        elif flag != "-c":
            flags.append(flag)
    flags.extend(["-fsyntax-only", "-Xclang", "-ast-dump=json", "-Xclang", "-ast-dump-filter=XOS::UI"])
    with subprocess.Popen(flags, cwd=job["directory"], text=True, encoding="utf-8",
                          stdout=subprocess.PIPE) as clang:
        catalog = decode(clang.stdout)
    if clang.returncode:
        raise ValueError("Clang could not describe the installed headers")
    counts = write_index(catalog, share)
    if previous and (previous / "public-api.json").is_file():
        old = json.loads((previous / "public-api.json").read_text(encoding="utf-8"))
        before = {tuple(row) for declarations in old.values() for row in declarations}
        after = {tuple(row) for declarations in catalog.values() for row in declarations}
        diff = {"removed": sorted(before - after), "added": sorted(after - before)}
        (share / "api-changes.json").write_text(json.dumps(diff, indent=2) + "\n", encoding="utf-8")
    return dict(counts)
