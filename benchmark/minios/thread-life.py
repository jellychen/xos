"""Build the same POSIX thread program for every native user ABI."""

import argparse
from pathlib import Path
import subprocess
import sys
import tempfile
import time

from smoke import MINIOS, PROMPT, boot, make


def check(build, arch, cores):
    """Require five complete runs, including a join of the initial thread."""
    folder = build / arch
    settings = (f"ARCH={arch}", f"BUILD={build}", f"SMP={cores}", "MEMORY=8M")
    make(*settings, "all", "thread-probe")
    image = folder / "threads.img"
    fixture = folder / "record"
    fixture.write_bytes(b"directory fixture")
    entries = [part for index in range(8) for part in ("--file", f"item{index}", fixture)]
    subprocess.run([sys.executable, MINIOS / "tools/pack-system.py", image, "--base",
                    folder / "system.img", "--elf", "lifecycle", folder / "thread-life.elf", *entries],
                   check=True)
    settings = (*settings, f"SYSTEM_IMAGE={image}")
    make(*settings, "all")
    samples = []

    def verify(console):
        console.expect(f"MiniOS {arch}\r\n".encode() + PROMPT)
        if arch == "arm64":
            console.command(b"cpus", f"online cpus {cores}\r\n".encode())
        for _ in range(5):
            if arch == "arm64":
                console.send(b"sh\r")
                console.expect(b"sh\r\nsh$ ")
            start = time.monotonic_ns()
            if arch == "arm64":
                console.send(b"exec lifecycle\r")
                console.expect(b"exec lifecycle\r\n")
                result = console.line()
                if not result.startswith(f"posix: status {37 << 8},".encode()):
                    raise AssertionError(result)
                console.expect(PROMPT)
            else:
                console.command(b"run lifecycle", f"user: status {37 + cores}\r\n".encode())
            samples.append(time.monotonic_ns() - start)

    boot(settings, "run-command", 15, verify)
    print(f"{arch} SMP={cores} lifecycle PASS ns {samples}", flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("arches", nargs="*")
    parser.add_argument("--build", type=Path)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="minios-threads-") as root:
        for target in args.arches or make("list-archs", capture=True).split():
            for count in ((1,) if target == "armv6" else (1, 4, 8)):
                check((args.build or Path(root)).resolve(), target, count)
