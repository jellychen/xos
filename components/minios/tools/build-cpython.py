#!/usr/bin/env python3
"""Build a static interpreter from an unmodified CPython 3.11.11 source archive."""

import argparse
import hashlib
import marshal
import os
from pathlib import Path
import re
import shlex
import subprocess
import sys
import tarfile
import tempfile

DIGEST = "2a9920c7a0cd236de33644ed980a13cbbc21058bfdc528febb6081575ed73be3"
CODECS = ("encodings", "encodings.aliases", "encodings.utf_8", "encodings.ascii", "encodings.latin_1")


def launcher(source, output):
    """Freeze just the startup codecs, leaving application imports to the guest filesystem."""
    with output.open("w") as stream:
        # Static musl refers to a weak dynamic table via a PC-relative instruction.
        print('#include "Python.h"\nconst long _DYNAMIC[2] = {0, 0};', file=stream)
        for i, name in enumerate(CODECS):
            filename = name.replace(".", "/") + (".py" if i else "/__init__.py")
            code = compile((source / "Lib" / filename).read_bytes(), filename, "exec")
            data = ",".join(map(str, marshal.dumps(code)))
            print(f"static const unsigned char code{i}[] = {{{data}}};", file=stream)
        print("static const struct _frozen modules[] = {", file=stream)
        for i, name in enumerate(CODECS):
            print(f'{{"{name}", code{i}, sizeof(code{i}), {int(i == 0)}, 0}},', file=stream)
        print("""{0}};
int main(int argc, char **argv) {
    PyImport_FrozenModules = modules;
    PyConfig config;
    PyConfig_InitPythonConfig(&config);
    config.site_import = 0;
    config.write_bytecode = 0;
    config.module_search_paths_set = 1;
    PyStatus status = PyWideStringList_Append(&config.module_search_paths, L"/bin");
    if (!PyStatus_Exception(status))
        status = PyConfig_SetString(&config, &config.home, L"/bin");
    if (!PyStatus_Exception(status))
        status = PyConfig_SetBytesArgv(&config, argc, argv);
    if (!PyStatus_Exception(status))
        status = Py_InitializeFromConfig(&config);
    PyConfig_Clear(&config);
    if (PyStatus_Exception(status))
        Py_ExitStatusException(status);
    return Py_RunMain();
}
""", file=stream)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("-j", "--jobs", type=int, default=4)
    args = parser.parse_args()
    if sys.version_info[:2] != (3, 11):
        parser.error("Use a 3.11 host interpreter to freeze matching bytecode")
    if hashlib.sha256(args.archive.read_bytes()).hexdigest() != DIGEST:
        parser.error("Expected the official Python-3.11.11.tar.xz archive")
    zig = shlex.split(os.environ.get("ZIG", "zig"))
    targets = subprocess.check_output([*zig, "targets"], text=True)
    triples = set(re.findall(r'"(aarch64-[a-z0-9_]+-musl)"', targets))
    if len(triples) != 1:
        parser.error("Expected one AArch64 musl target")
    target = triples.pop()
    args.output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="minios-python-") as work:
        with tarfile.open(args.archive) as archive:
            archive.extractall(work, filter="data")
        source = Path(work) / "Python-3.11.11"
        cc = [*zig, "cc", "-target", target]
        host = target.replace("aarch64-", "aarch64-unknown-")
        build = subprocess.check_output(["./config.guess"], cwd=source, text=True).strip()
        env = dict(os.environ, CC=shlex.join(cc), AR="llvm-ar", RANLIB="llvm-ranlib",
                   READELF="llvm-readelf", CFLAGS="-Oz -ffunction-sections -fdata-sections",
                   LDFLAGS="-static -Wl,--gc-sections", ac_cv_file__dev_ptmx="no",
                   ac_cv_file__dev_ptc="no", ac_cv_buggy_getaddrinfo="no")
        subprocess.run(["./configure", "--host="+host, "--build="+build,
                        "--with-build-python="+sys.executable, "--without-ensurepip",
                        "--disable-test-modules"], check=True, cwd=source, env=env)
        subprocess.run(["make", f"-j{args.jobs}", "EXTRA_CFLAGS=-Wno-date-time", "libpython3.11.a"],
                       check=True, cwd=source, env=env)
        launcher(source, source / "launcher.c")
        subprocess.run([*cc, "-Oz", "-I.", "-IInclude", "-static", "-Wl,--gc-sections",
                        "-Wl,--image-base=0x23f000000", "-Wl,-z,max-page-size=4096", "launcher.c",
                        "libpython3.11.a", "-lm", "-lpthread", "-ldl", "-o", "interpreter"],
                       cwd=source, check=True)
        subprocess.run(["llvm-strip", "-o", args.output.resolve(), source / "interpreter"], check=True)


if __name__ == "__main__":
    main()
