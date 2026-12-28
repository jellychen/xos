#!/usr/bin/env python3
"""Compare identical static musl machine code on two AArch64 kernels under QEMU TCG."""

import argparse
import hashlib
import math
import os
from pathlib import Path
import re
import shlex
import statistics
import subprocess
import sys
import tempfile

from smoke import KERNEL_WORKLOADS, MINIOS, boot, expect_arm64_boot, make


def initramfs(program):
    """Build a minimal newc archive with a serial console and the benchmark as PID 1."""
    data = bytearray()
    for inode, (name, mode, minor, payload) in enumerate((
        ("dev", 0o40755, 0, b""),
        ("dev/pts", 0o40755, 0, b""),
        ("dev/ptmx", 0o120777, 0, b"pts/ptmx"),
        ("dev/console", 0o20600, 1, b""),
        ("bin", 0o40755, 0, b""),
        ("bin/benchmark", 0o100755, 0, program),
        ("init", 0o100755, 0, program),
        ("TRAILER!!!", 0, 0, b""),
    ), 1):
        fields = (inode, mode, 0, 0, 1, 0, len(payload), 0, 0, 5 if minor else 0, minor,
                  len(name) + 1, 0)
        data.extend(("070701" + "".join(f"{value:08x}" for value in fields) + name + "\0").encode())
        data.extend(bytes(-len(data) % 4))
        data.extend(payload)
        data.extend(bytes(-len(data) % 4))
    return data + bytes(-len(data) % 512)


def prepare(args, build):
    """Build one binary for the low-memory boot and every paired measurement."""
    settings = ("ARCH=arm64", f"BUILD={build}", "GIC=3", "SMP=1", "MEMORY=8M")
    for tool in (["qemu-system-aarch64", "--version"], [*shlex.split(args.zig), "version"]):
        print(tool[0], subprocess.check_output(tool, text=True).splitlines()[0])
    make(*settings, "all")
    program = build / "benchmark"
    targets = subprocess.check_output([*shlex.split(args.zig), "targets"], text=True)
    triples = set(re.findall(r'"(aarch64-[a-z0-9_]+-musl)"', targets))
    if len(triples) != 1:
        raise RuntimeError(f"Expected one AArch64 musl target, got {sorted(triples)}")
    triple = triples.pop()
    objects = []
    for name in ("timed-queue", "network-cycle", "terminal-cycle", "resource-cycle"):
        output = build / (name + ".o")
        subprocess.run([*shlex.split(args.zig), "cc", "-target", triple, "-mcpu=cortex_a53",
                        "-O2", "-std=c++20", "-fno-exceptions", "-fno-rtti", "-fno-pie",
                        "-fno-pic", "-c", str(Path(__file__).with_name(name + ".cc")),
                        "-o", str(output)], check=True)
        objects.append(str(output))
    subprocess.run([*shlex.split(args.zig), "cc", "-target", triple, *objects,
                    "-mcpu=cortex_a53", "-O2", "-std=c17", "-static", "-fno-pie",
                    "-fno-pic", "-s", "-pthread", "-DMINIOS_COMPARE", "-I", str(MINIOS),
                    str(Path(__file__).with_name("ring-bench.c")),
                    str(Path(__file__).with_name("events.c")),
                    str(Path(__file__).with_name("kernel-bench.c")),
                    "-o", str(program)], check=True)
    image = build / "system.img"
    subprocess.run([sys.executable, str(MINIOS / "tools/pack-system.py"), str(image),
                    "--base", str(build / "arm64/system.img"), "--compat-elf", "benchmark",
                    str(program)], check=True)
    archive = build / "initramfs"
    archive.write_bytes(initramfs(program.read_bytes()))
    print("Reference Image SHA256", hashlib.sha256(args.reference.read_bytes()).hexdigest())
    print("Shared ELF SHA256", hashlib.sha256(program.read_bytes()).hexdigest())

    def run_mini(console, rows):
        expect_arm64_boot(console, False)
        console.send(b"sh\r")
        console.expect(b"sh\r\nsh$ ")
        console.send(b"exec benchmark\r")
        console.expect(b"exec benchmark\r\n")
        row = []
        for label in KERNEL_WORKLOADS:
            console.expect(label.encode() + b" ")
            row.append(int(console.line()))
        status = console.line()
        if status != b"events OK":
            raise RuntimeError(f"Event tests failed: {status!r}")
        console.expect(b"posix: status 0, timer preemptions ")
        if not console.line().isdigit() or min(row) <= 0:
            raise RuntimeError("Invalid low-memory or benchmark result")
        rows.append(row)

    low = []
    make(*settings, f"SYSTEM_IMAGE={image}", "size-check")
    boot((*settings, f"SYSTEM_IMAGE={image}"), "run-command", args.boot_timeout,
         lambda console: run_mini(console, low), ["-accel", "tcg,thread=single"])
    print("MiniOS 1 vCPU 8 MiB (excluded from ratios):", low[0], flush=True)
    return run_mini


def compare(args, build, cpus, run_mini):
    print(f"Configuration: {cpus} vCPUs, 128 MiB, GICv3", flush=True)
    settings = ("ARCH=arm64", f"BUILD={build}", f"SMP={cpus}", "GIC=3", "MEMORY=128M")
    image = build / "system.img"
    archive = build / "initramfs"
    accel = ["-accel", "tcg,thread=single" if cpus == 1 else "tcg,thread=multi"]
    reference = ["qemu-system-aarch64", "-machine", "virt,gic-version=3", "-cpu", "cortex-a53",
             "-m", "128M", "-smp", str(cpus), "-display", "none", "-monitor", "none", "-nic", "none",
             "-serial", "stdio", "-no-reboot", *accel, "-kernel", str(args.reference),
             "-initrd", str(archive), "-append", "console=ttyAMA0 rdinit=/init panic=-1"]
    results = {"Reference": [], "MiniOS": []}

    def run_reference():
        output = subprocess.run(reference, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                timeout=args.boot_timeout, check=True).stdout.decode(errors="replace")
        if "events OK" not in output or "Kernel panic" in output:
            raise RuntimeError(output[-1800:])
        if not results["Reference"]:
            print(next((line for line in output.splitlines() if " version " in line), ""))
        row = []
        for label in KERNEL_WORKLOADS:
            match = re.search(rf"^{label} (\d+)\s*$", output, re.MULTILINE)
            if not match:
                raise RuntimeError(output[-1800:])
            row.append(int(match[1]))
        results["Reference"].append(row)

    for i in range(args.runs):
        for system in (("Reference", "MiniOS") if i % 2 == 0 else ("MiniOS", "Reference")):
            if system == "Reference":
                run_reference()
            else:
                boot((*settings, f"SYSTEM_IMAGE={image}"), "run-command", args.boot_timeout,
                     lambda console: run_mini(console, results["MiniOS"]), accel)
            print(system, results[system][-1], flush=True)
    print("Median ns/op                  Reference    MiniOS  Reference/MiniOS")
    missed = []
    for i, name in enumerate(KERNEL_WORKLOADS):
        reference_ns, mini_ns = (statistics.median(row[i] for row in samples)
                             for samples in results.values())
        if min(reference_ns, mini_ns) <= 0:
            raise RuntimeError("Invalid elapsed time")
        ratio = reference_ns / mini_ns
        print(f"{name:27} {reference_ns:7.0f}   {mini_ns:7.0f}    {ratio:6.2f}x")
        if i and ratio < args.target:
            missed.append(name)
    total = len(KERNEL_WORKLOADS) - 1
    print(f"Kernel workloads meeting {args.target:g}x: {total - len(missed)}/{total}")
    print(f"Kernel target {args.target:g}x per workload (excluding malloc):",
          "NOT MET " + ", ".join(missed) if missed else "PASS")
    return not missed


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--reference", required=True, type=Path, help="AArch64 Reference Image with PL011 and initramfs")
    parser.add_argument("--zig", default=os.getenv("ZIG", "zig"))
    parser.add_argument("--cpus", type=int, nargs="+", default=[1], help="CPU counts to test on both systems")
    parser.add_argument("--runs", type=int, default=5)
    parser.add_argument("--boot-timeout", type=int, default=180,
                        help="Wall-clock watchdog in seconds for slow emulators, outside guest timing")
    parser.add_argument("--target", type=float, default=3, help="Minimum speedup for each kernel workload")
    args = parser.parse_args()
    if min(args.cpus) < 1 or args.boot_timeout < 1 or args.runs < 1 or not math.isfinite(args.target) or args.target <= 0:
        parser.error("cpus, runs and target must be positive")
    with tempfile.TemporaryDirectory() as tmp:
        build = Path(tmp)
        run_mini = prepare(args, build)
        # Keep the remaining CPU counts even if one misses its performance target.
        passed = [compare(args, build, cpus, run_mini) for cpus in args.cpus]
        sys.exit(0 if all(passed) else 1)
