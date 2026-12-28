#!/usr/bin/env python3
"""Build the default MiniOS kernels and collect their boot assets for QEMU."""

import argparse
from hashlib import sha256
from pathlib import Path
import shlex
import subprocess
import tempfile
from zipfile import ZIP_DEFLATED, ZipFile

ROOT = Path(__file__).resolve().parents[1]


def make(*arguments):
    """Use the same build rules and emulator arguments as standalone Make."""
    return subprocess.check_output(["make", "--no-print-directory", "-s", *arguments],
                                   cwd=ROOT, text=True).strip()


def bundle(build):
    """Publish one archive only after every boot image passes the size check."""
    build.mkdir(parents=True, exist_ok=True)
    files = {}
    commands = []
    sizes = []
    arches = make("list-archs").split()
    arches.append("armv6-192k")
    for target in arches:
        compact = target == "armv6-192k"
        arch = "armv6" if compact else target
        directory = build / "adaptive" if compact else build
        settings = (f"ARCH={arch}", f"BUILD={directory}", "SMP=4" if arch == "arm64" else "SMP=1")
        if compact:
            settings += ("RAM_PROFILE=adaptive", "MEMORY=192K", "STRIP_KERNEL=1")
        make(*settings, "all", "user-sdk")
        command = shlex.split(make(*settings, "run-command"))
        folder = directory / arch

        # Only AArch64 loads its system volume separately. PC boards boot
        # the flat multiboot image, while the remaining ports use ELF.
        assets = ["minios.bin" if arch in ("x86", "x64") else "minios.elf"]
        if arch == "arm64":
            assets.append("system.img")
        size = 0
        for filename in assets:
            asset = folder / filename
            name = f"images/{target}/{filename}"
            data = asset.read_bytes()
            if not data or not any(str(asset) in argument for argument in command):
                raise ValueError(f"boot arguments do not reference a valid {asset}")
            command = [argument.replace(str(asset), name) for argument in command]
            files[name] = data
            size += len(data)
        if size >= 10_000_000:
            raise ValueError(f"{arch} boot files exceed the image budget")
        commands.append(f"    {target}) exec {shlex.join(command)} ;;")
        sizes.append(f"{target:<14} {size:>9} bytes")
        print(sizes[-1], flush=True)

    files["run.sh"] = ("#!/bin/sh\nset -eu\n"
                       'cd "$(dirname "$0")"\n'
                       'case "${1:-arm64}" in\n' + "\n".join(commands) +
                       f'\n    *) echo "Choose one of {", ".join(arches)}" >&2; exit 2 ;;\n'
                       "esac\n").encode()
    files["README.txt"] = (
        "MiniOS QEMU boot images\n\n"
        "Install QEMU system emulation for the target CPU and put it on PATH.\n"
        "From this directory run sh run.sh arm64 or substitute a target listed below.\n"
        "The monitor accepts info, mem and halt. On each full image enter sh,\n"
        "then try uname -a, echo hello | wc -c and exit.\n"
        "Use sh run.sh armv6-192k for the compact profile with 192 KiB of RAM.\n"
        "This profile omits the user shell and utilities. Try run hello instead.\n"
        "Networking is disconnected. Changes to the RAM filesystem are temporary.\n"
        "The emulator and compilers are not bundled. Use Ctrl-C to stop QEMU from the terminal.\n\n"
        "Boot files by target\n" + "\n".join(sizes) + "\n").encode()
    files["SHA256SUMS"] = "".join(f"{sha256(data).hexdigest()}  {name}\n"
                                  for name, data in sorted(files.items())).encode()

    output = build / "minios-qemu.zip"
    with tempfile.TemporaryDirectory(dir=build) as scratch:
        temporary = Path(scratch) / output.name
        with ZipFile(temporary, "w", ZIP_DEFLATED) as archive:
            for name, data in files.items():
                archive.writestr(f"minios-qemu/{name}", data)
        temporary.replace(output)
    print(output)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build", type=Path, default=ROOT / "build")
    bundle(parser.parse_args().build.resolve())
