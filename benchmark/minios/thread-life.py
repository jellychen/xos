"""Build the same POSIX thread program for every native user ABI."""

import argparse
from pathlib import Path
import subprocess
import sys
import tempfile
import time

from smoke import MINIOS, PROMPT, boot, make


EXIT_MARKERS = {
    "lifecycle": 37,
    "sync": 38,
    "keys": 39,
    "sem": 40,
    "clock": 41,
    "fork": 42,
    "cancel": 43,
    "policy": 44,
    "pipe": 45,
    "exec": 46,
    "inet": 47,
    "heap": 48,
    "shared": 49,
    "named": 50,
    "truncate": 51,
    "residency": 52,
}


def check(build, arch, cores, program, wrap=False, repeat=5, shell=True):
    """Require complete runs, checking the program-specific exit marker."""
    lifecycle = program == "lifecycle"
    executable = "thread-life.elf" if lifecycle else f"thread-{program}.elf"
    marker = EXIT_MARKERS[program]
    folder = build / arch
    settings = (f"ARCH={arch}", f"BUILD={build}", f"SMP={cores}", "MEMORY=8M")
    make(*settings, "all", "thread-probe")
    image = folder / "threads.img"
    fixture = folder / "record"
    fixture.write_bytes(b"directory fixture")
    entries = [part for index in range(8) for part in ("--file", f"item{index}", fixture)]
    if program == "exec":
        entries.extend(["--elf", "receiver", folder / "exec-receiver.elf"])
    # Without the shell, let the monitor load the probe directly from the
    # unused /bin/sh slot in this test image. Keep the normal exit checks.
    direct = arch == "arm64" and not shell
    name = "sh" if direct else program
    subprocess.run([sys.executable, MINIOS / "tools/pack-system.py", image, "--base",
                    folder / "system.img", "--elf", name, folder / executable, *entries],
                   check=True)
    settings = (*settings, f"SYSTEM_IMAGE={image}")
    make(*settings, "all")
    samples = []
    failures = []

    def verify(console):
        console.expect(f"MiniOS {arch}\r\n".encode() + PROMPT)
        if arch == "arm64":
            console.command(b"cpus", f"online cpus {cores}\r\n".encode())
        previous = None
        for iteration in range(len(samples) + len(failures), repeat):
            if wrap and iteration == 1:
                time.sleep(29)
            if arch == "arm64" and not direct:
                console.send(b"sh\r")
                console.expect(b"sh\r\nsh$ ")
            start = time.monotonic_ns()
            command = b"sh" if direct else f"{'exec' if arch == 'arm64' else 'run'} {program}".encode()
            console.send(command + b"\r")
            console.expect(command + b"\r\n")
            if program == "clock":
                sample = console.line()
                if len(sample.split()) != 3:
                    raise AssertionError(sample)
                wall, seconds, fraction = (int(part, 16) for part in sample.split())
                instant = seconds * 1_000_000_000 + fraction
                if abs(wall - time.time()) > 5:
                    raise AssertionError((arch, "RTC", wall, time.time()))
                if previous is not None and instant - previous < 14_000_000:
                    raise AssertionError((arch, previous, instant))
                if wrap and iteration == 1:
                    elapsed = instant - previous
                    if not 28_000_000_000 <= elapsed <= 32_000_000_000:
                        raise AssertionError((arch, "counter wrap", elapsed))
                    print(arch, "idle elapsed ns", elapsed, flush=True)
                previous = instant
            if program in ("heap", "truncate") and arch == "arm64":
                # Check each intentional child fault. The parent verifies the precise signal.
                for access in range(2 if program == "heap" else 6):
                    console.expect(b"posix: user fault pid ")
                    pid = console.line()
                    if not pid.isdigit() or not int(pid):
                        raise AssertionError((access, pid))
            result = console.line()
            if arch == "arm64":
                passed = result.startswith(f"posix: status {marker << 8},".encode())
            else:
                passed = result == f"user: status {marker + cores if lifecycle else marker}".encode()
            console.expect(PROMPT)
            elapsed = time.monotonic_ns() - start
            if passed:
                samples.append(elapsed)
            else:
                failures.append((iteration, result, elapsed))
                if lifecycle:
                    # Interrupted directory publication can leave exclusive-create fixtures.
                    # Preserve this failure and start the remaining rounds on a clean volume.
                    return

    while len(samples) + len(failures) < repeat:
        boot(settings, "run-command", 15, verify)
    status = "FAIL" if failures else "PASS"
    print(f"{arch} SMP={cores} {program} {status} ns {samples}", flush=True)
    if failures:
        print(f"{arch} SMP={cores} {program} errors {failures}", flush=True)
    return not failures


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("arches", nargs="*")
    parser.add_argument("--build", type=Path)
    parser.add_argument("--program", choices=EXIT_MARKERS)
    parser.add_argument("--wrap", action="store_true",
                        help="Check single-core Malta Count across a 29-second idle interval")
    parser.add_argument("--repeat", type=int, default=5)
    parser.add_argument("--cores", type=int, choices=(1, 4, 8))
    args = parser.parse_args()
    if args.repeat < 1 or (args.wrap and (args.repeat < 2 or args.cores not in (None, 1))):
        parser.error("invalid repetition or wrap configuration")
    if args.wrap:
        if args.program not in (None, "clock") or set(args.arches) - {"mips", "mipsel"}:
            parser.error("--wrap requires the clock program and Malta targets")
        args.arches = args.arches or ["mips", "mipsel"]
        args.program = "clock"
    modules = set(make("list-modules", capture=True).split())
    programs = [args.program] if args.program else list(EXIT_MARKERS)
    for name, option in (("named", "named_memory"), ("truncate", "named_memory"),
                         ("inet", "network")):
        if name in programs and option not in modules:
            if args.program:
                parser.error(f"{name} requires the {option} module")
            programs.remove(name)
            print(f"{name} skipped, {option} disabled", flush=True)
    with tempfile.TemporaryDirectory(prefix="minios-threads-") as root:
        success = True
        for target in args.arches or make("list-archs", capture=True).split():
            available = (1,) if args.wrap or target == "armv6" else (1, 4, 8)
            if args.cores and args.cores not in available:
                parser.error(f"{target} does not support this topology")
            for count in ((args.cores,) if args.cores else available):
                for program in programs:
                    success &= check((args.build or Path(root)).resolve(), target, count,
                                     program, args.wrap, args.repeat, shell="shell" in modules)
        raise SystemExit(0 if success else 1)
