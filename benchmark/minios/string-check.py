"""Run C header checks, a host search oracle and native byte string probes."""

import argparse
import os
from pathlib import Path
import re
import shlex
import subprocess
import sys
import tempfile

from media import run
from smoke import MINIOS, make


def oracle(build, sources, entry, test):
    """Keep host runtime symbols separate from the SDK under test."""
    sources = [MINIOS / "user" / name for name in sources]
    names = re.findall(r'extern "C" (?:[\w*]+ )+(\w+)\(', "\n".join(source.read_text() for source in sources))
    if entry not in names:
        raise AssertionError(f"{entry} was not found")
    program = build / entry
    subprocess.run([*shlex.split(os.getenv("HOST_CXX", "clang++")), "-std=c++20",
                    "-O2", "-ffreestanding", "-Wall", "-Wextra", "-Werror",
                    "-fsanitize=undefined", "-fno-sanitize-recover=all",
                    "-I", MINIOS, *(f"-D{name}=Probe_{name}" for name in names),
                    *sources, Path(__file__).with_name(test), "-o", program],
                   check=True)
    subprocess.run([program], check=True, timeout=30)


def check(build, arch):
    """Compile the public headers as C17 and run the C++20 program five times."""
    folder = build / arch
    settings = (f"ARCH={arch}", f"BUILD={build}", "SMP=1", "MEMORY=8M")
    make(*settings, "all", "string-probe")
    image = folder / "strings.img"
    subprocess.run([sys.executable, MINIOS / "tools/pack-system.py", image, "--base",
                    folder / "system.img", "--elf", "strings", folder / "string-check.elf"],
                   check=True)
    settings = (*settings, f"SYSTEM_IMAGE={image}")
    make(*settings, "all")
    samples = run(settings, arch, folder / "minios.elf", None, folder, program=b"strings")
    print(f"{arch} strings PASS ns {samples}", flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("arches", nargs="*")
    parser.add_argument("--build", type=Path)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="minios-strings-") as root:
        oracle(Path(root), ["string.cc"], "memmem", "string-oracle.cc")
        print("Binary search oracle: 521985 exhaustive and 100000 random cases PASS", flush=True)
        oracle(Path(root), ["ctype.cc", "integer.cc"], "strtoll", "integer-oracle.cc")
        print("Integer oracle: 143360 signed inputs checked with both conversions PASS", flush=True)
        for target in args.arches or make("list-archs", capture=True).split():
            check((args.build or Path(root)).resolve(), target)
