#!/usr/bin/env python3
"""Build a static MicroPython Unix ELF for MiniOS using a supplied AArch64 musl SDK."""

import argparse
import os
from pathlib import Path
import shlex
import shutil
import subprocess
import tempfile


def executable(command):
    """Resolve build tools before handing their paths to the upstream makefile."""
    resolved = shutil.which(command)
    if resolved is None:
        raise ValueError(f"Tool not found: {command}")
    return str(Path(resolved).absolute())


def required_file(path):
    if not path.is_file():
        raise ValueError(f"Required file not found: {path}")
    return str(path)


def build(source, sysroot, builtins, output, jobs):
    port = source / "ports" / "unix"
    required_file(port / "Makefile")
    required_file(port / "variants" / "minimal" / "mpconfigvariant.mk")
    library = sysroot / "lib"
    crt1, crti, crtn, libc = (
        required_file(library / name) for name in ("crt1.o", "crti.o", "crtn.o", "libc.a")
    )
    required_file(sysroot / "include" / "unistd.h")
    required_file(builtins)

    compiler = [executable(os.environ.get("CLANG", "clang")),
                "--target=" + os.environ.get("MUSL_TARGET", "aarch64-unknown-musl"),
                "-isystem", str(sysroot / "include"), f"--sysroot={sysroot}", "-mcpu=cortex-a53"]
    linker = executable(os.environ.get("LD_LLD", "ld.lld"))
    link_prefix = [
        f"-fuse-ld={linker}", "-nostdlib", "-static", "-Wl,-z,max-page-size=4096",
        "-Wl,--build-id=none,--strip-all", crt1, crti,
    ]
    libraries = ["-Wl,--start-group", libc, str(builtins), "-Wl,--end-group", crtn]
    flags = [
        "-fno-pic", "-fno-pie", "-DMICROPY_PY_IO=1", "-DMICROPY_PY_IO_FILEIO=1",
        "-DMICROPY_PY_SYS=1",
    ]

    # Building the upstream Unix port leaves its source tree untouched.
    with tempfile.TemporaryDirectory(prefix="minios-micropython-") as temporary:
        scratch = Path(temporary)
        wrapper = scratch / "cc"
        wrapper.write_text(
            "#!/bin/sh\n"
            "for arg do\n"
            '    case "$arg" in\n'
            f'        -c|-E|-S|-M|-MM) exec {shlex.join(compiler)} "$@" ;;\n'
            "    esac\n"
            "done\n"
            f'exec {shlex.join(compiler + link_prefix)} "$@" {shlex.join(libraries)}\n',
            encoding="utf-8",
        )
        wrapper.chmod(0o755)
        image = scratch / "build"
        # Pass Unix to the upstream build so a macOS host uses ELF linker flags.
        subprocess.run(
            ["make", "-C", str(port), f"-j{jobs}", "UNAME_S=Unix",
             "VARIANT=minimal", f"BUILD={image}", f"CC={shlex.quote(str(wrapper))}",
             f"CFLAGS_EXTRA={shlex.join(flags)}", "STRIP=",
             f"SIZE={shlex.quote(executable(os.environ.get('LLVM_SIZE', 'llvm-size')))}"],
            check=True,
        )
        output.parent.mkdir(parents=True, exist_ok=True)
        with tempfile.NamedTemporaryFile(dir=output.parent, delete=False) as destination:
            staged = Path(destination.name)
            try:
                with (image / "micropython").open("rb") as stream:
                    shutil.copyfileobj(stream, destination)
                destination.close()
                staged.replace(output)
            finally:
                staged.unlink(missing_ok=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source", type=Path, required=True, help="MicroPython 1.27 source tree")
    parser.add_argument("--sysroot", type=Path, required=True, help="AArch64 musl sysroot")
    parser.add_argument("--builtins", type=Path, required=True, help="AArch64 compiler-rt builtins archive")
    parser.add_argument("--output", type=Path, required=True, help="Destination static ELF")
    parser.add_argument("--jobs", type=int, default=min(12, os.cpu_count() or 1))
    options = parser.parse_args()
    if options.jobs < 1:
        parser.error("--jobs must be positive")
    try:
        build(options.source.resolve(), options.sysroot.resolve(), options.builtins.resolve(),
              options.output.resolve(), options.jobs)
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        parser.exit(1, f"MicroPython build failed: {error}\n")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
