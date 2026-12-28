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
    "resources": 71,
    "identity": 72,
    "numbers": 73,
    "scan": 74,
    "floating": 75,
    "locale": 76,
    "codec": 77,
    "wide": 78,
    "utfout": 79,
    "utfscan": 80,
    "wideio": 81,
    "memoryio": 82,
    "widemem": 83,
    "cthread": 84,
    "cwait": 85,
    "tlocal": 86,
    "assertion": 87,
    "pipe": 45,
    "exec": 46,
    "inet": 47,
    "heap": 48,
    "shared": 49,
    "named": 50,
    "truncate": 51,
    "residency": 52,
    "sigmask": 53,
    "sigwait": 54,
    "jobs": 55,
    "handlers": 56,
    "interrupt": 57,
    "sigstack": 58,
    "mux": 59,
    "muxwait": 60,
    "gate": 61,
    "paths": 63,
    "streams": 64,
    "format": 65,
    "links": 66,
    "messages": 67,
    "terminal": 70,
    "sockets": 68,
}


TIMED_PROGRAMS = {"gate", "paths", "streams", "format", "links", "messages", "sockets",
                  "terminal", "resources", "identity", "numbers", "scan", "floating",
                  "locale", "codec", "wide", "utfout", "utfscan",
                  "wideio", "memoryio", "widemem", "cthread", "cwait", "tlocal", "assertion"}


def prepare(settings, folder, program, direct):
    """Package one test ELF, keeping the exact image for each CPU count."""
    executable = "thread-life.elf" if program == "lifecycle" else f"thread-{program}.elf"
    image = folder / "threads.img"
    fixture = folder / "record"
    fixture.write_bytes(b"directory fixture")
    entries = [part for index in range(8) for part in ("--file", f"item{index}", fixture)]
    if program == "exec":
        entries.extend(["--elf", "receiver", folder / "exec-receiver.elf"])
    # Without the shell, let the monitor load the probe directly from the
    # unused /bin/sh slot in this test image. Keep the normal exit checks.
    name = "sh" if direct else program
    subprocess.run([sys.executable, MINIOS / "tools/pack-system.py", image, "--base",
                    folder / "system.img", "--elf", name, folder / executable, *entries],
                   check=True)
    settings = (*settings, f"SYSTEM_IMAGE={image}")
    make(*settings, "all")
    return settings


def check(settings, arch, cores, program, wrap, repeat, direct):
    """Boot a fresh machine for this topology and check the program-specific exit marker."""
    settings = (*settings, f"SMP={cores}")
    lifecycle = program == "lifecycle"
    marker = EXIT_MARKERS[program]
    samples = []
    timings = []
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
            if program in TIMED_PROGRAMS and result.startswith(program.encode() + b" "):
                measurement = int(result[len(program) + 1:], 16)
                if measurement <= 0:
                    raise AssertionError(result)
                timings.append(measurement)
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
    if program in TIMED_PROGRAMS and not failures:
        if len(timings) != repeat:
            raise AssertionError((arch, cores, f"missing {program} samples", timings))
        print(f"{arch} SMP={cores} {program}-cycle ns/op {timings}", flush=True)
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
    parser.add_argument("--cores", type=int, choices=range(1, 9))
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
                         ("numbers", "arithmetic"), ("numbers", "inttypes"),
                         ("floating", "float_input"),
                         ("locale", "locale"), ("locale", "langinfo"),
                         ("codec", "multibyte"), ("wide", "wide"),
                         ("cthread", "c_threads"), ("cwait", "c_threads"),
                         ("tlocal", "c_threads"), ("assertion", "assertions"),
                         ("wideio", "wide_io"), ("memoryio", "memstream"),
                         ("widemem", "wide_io"), ("widemem", "memstream"),
                         ("utfout", "utf8"), ("utfout", "stdio"),
                         ("utfscan", "utf8"), ("utfscan", "scanf"), ("utfscan", "stdio"),
                         ("scan", "scanf"), ("scan", "inttypes"),
                         ("identity", "libgen"), ("identity", "identity"), ("identity", "endian"),
                         ("terminal", "pty"),
                         ("sockets", "local_sockets"),
                         ("messages", "mqueue"),
                         ("links", "symlinks"), ("paths", "glob"), ("streams", "stdio"), ("format", "stdio"),
                         ("gate", "named_semaphore"), ("inet", "network")):
        if name in programs and option not in modules:
            if args.program:
                parser.error(f"{name} requires the {option} module")
            programs.remove(name)
            print(f"{name} skipped, {option} disabled", flush=True)
    with tempfile.TemporaryDirectory(prefix="minios-threads-") as root:
        success = True
        for target in args.arches or make("list-archs", capture=True).split():
            available = (1,) if args.wrap or target == "armv6" else (1, 4, 8)
            if args.cores and available == (1,) and args.cores != 1:
                parser.error(f"{target} does not support this topology")
            build = (args.build or Path(root)).resolve()
            settings = (f"ARCH={target}", f"BUILD={build}", "MEMORY=8M")
            direct = target == "arm64" and "shell" not in modules
            # SMP sets the emulator topology. Build all probes once, and only
            # relink the foreground kernel when its embedded volume changes.
            make(*settings, "all", "thread-probe")
            for program in programs:
                launch = prepare(settings, build / target, program, direct)
                for count in ((args.cores,) if args.cores else available):
                    success &= check(launch, target, count, program, args.wrap, args.repeat, direct)
        raise SystemExit(0 if success else 1)
