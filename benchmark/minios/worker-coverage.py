"""Track the CPU bitmap across repeated eight-core foreground launches."""

import argparse
from pathlib import Path
import statistics
import subprocess
import sys
import tempfile
import time

from smoke import MINIOS, PROMPT, boot, make


def check(arch, build, rounds):
    """Run the same two workloads and retain failures without discarding later samples."""
    settings = (f"ARCH={arch}", f"BUILD={build}", "SMP=8", "MEMORY=8M")
    source = Path(__file__).resolve().with_name("foreground.cc")
    make(*settings, f"FOREGROUND_TEST_SOURCE={source}", "all", "foreground-probes")
    folder = build / arch
    image = folder / "coverage.img"
    programs = ("parallel", "compute")
    entries = []
    for program in programs:
        entries.extend(("--elf", program, folder / "user" / f"probe-{program.upper()}.elf"))
    subprocess.run([sys.executable, MINIOS / "tools/pack-system.py", image,
                    "--base", folder / "system.img", *entries], check=True)
    settings = (*settings, f"SYSTEM_IMAGE={image}")
    make(*settings, "all")
    failures = []
    samples = {program: [] for program in programs}

    def verify(console):
        console.expect(f"MiniOS {arch}\r\n".encode() + PROMPT)
        for index in range(rounds):
            for program in programs:
                command = f"run {program}".encode()
                start = time.monotonic_ns()
                console.send(command + b"\r")
                console.expect(command + b"\r\n")
                line = console.line()
                status = line if line.startswith(b"user:") else console.line()
                console.expect(PROMPT)
                if line != b"8" or status != b"user: status 0":
                    failures.append((index, program, line, status))
                else:
                    samples[program].append(time.monotonic_ns() - start)
        console.command(b"mem", b"free pages 16/16\r\n")

    boot(settings, "run-command", 15, verify)
    for program, values in samples.items():
        print(arch, program, len(values), rounds, "median ns",
              statistics.median(values) if values else None, flush=True)
    print(arch, "failures", failures, flush=True)
    return not failures


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("arches", nargs="+")
    parser.add_argument("--rounds", type=int, default=100)
    args = parser.parse_args()
    if args.rounds < 1:
        parser.error("--rounds must be positive")
    with tempfile.TemporaryDirectory(prefix="minios-workers-") as root:
        results = [check(arch, Path(root), args.rounds) for arch in args.arches]
    raise SystemExit(0 if all(results) else 1)
