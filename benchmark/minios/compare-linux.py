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

from smoke import MINIOS, boot, expect_arm64_boot, make

LABELS = ("malloc-free-64", "map-touch-unmap", "pipe-writev-readv", "eventfd-epoll", "thread-pipe-roundtrip")


def initramfs(program):
    """Build a minimal newc archive with a serial console and the benchmark as PID 1."""
    data = bytearray()
    for inode, (name, mode, minor, payload) in enumerate((
        ("dev", 0o40755, 0, b""),
        ("dev/console", 0o20600, 1, b""),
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


def compare(args, build):
    print(f"Configuration: {args.cpus} vCPUs, 128 MiB, GICv3", flush=True)
    settings = ("ARCH=arm64", f"BUILD={build}", f"SMP={args.cpus}", "GIC=3", "MEMORY=128M")
    for tool in (["qemu-system-aarch64", "--version"], [*shlex.split(args.zig), "version"]):
        print(tool[0], subprocess.check_output(tool, text=True).splitlines()[0])
    make(*settings, "all")
    program = build / "benchmark"
    subprocess.run([*shlex.split(args.zig), "cc", "-target", "aarch64-linux-musl",
                    "-mcpu=cortex_a53", "-O2", "-std=c17", "-static", "-fno-pie",
                    "-fno-pic", "-s", "-pthread", "-DMINIOS_COMPARE",
                    str(Path(__file__).with_name("events.c")),
                    str(Path(__file__).with_name("kernel-bench.c")),
                    "-o", str(program)], check=True)
    image = build / "system.img"
    subprocess.run([sys.executable, str(MINIOS / "tools/pack-system.py"), str(image),
                    "--base", str(build / "arm64/system.img"), "--linux-elf", "benchmark",
                    str(program)], check=True)
    archive = build / "initramfs"
    archive.write_bytes(initramfs(program.read_bytes()))
    accel = ["-accel", "tcg,thread=single" if args.cpus == 1 else "tcg,thread=multi"]
    linux = ["qemu-system-aarch64", "-machine", "virt,gic-version=3", "-cpu", "cortex-a53",
             "-m", "128M", "-smp", str(args.cpus), "-display", "none", "-monitor", "none", "-nic", "none",
             "-serial", "stdio", "-no-reboot", *accel, "-kernel", str(args.linux),
             "-initrd", str(archive), "-append", "console=ttyAMA0 rdinit=/init panic=-1"]
    print("Linux Image SHA256", hashlib.sha256(args.linux.read_bytes()).hexdigest())
    print("Shared ELF SHA256", hashlib.sha256(program.read_bytes()).hexdigest())
    results = {"Linux": [], "MiniOS": []}

    def run_mini(console):
        expect_arm64_boot(console, False)
        console.send(b"sh\r")
        console.expect(b"sh\r\nsh$ ")
        console.send(b"exec benchmark\r")
        console.expect(b"exec benchmark\r\n")
        row = []
        for label in LABELS:
            console.expect(label.encode() + b" ")
            row.append(int(console.line()))
        console.expect(b"events OK\r\n")
        console.expect(b"posix: status 0, timer preemptions ")
        results["MiniOS"].append(row)

    def run_linux():
        output = subprocess.run(linux, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                timeout=60, check=True).stdout.decode(errors="replace")
        if "events OK" not in output or "Kernel panic" in output:
            raise RuntimeError(output[-1800:])
        if not results["Linux"]:
            print(next((line for line in output.splitlines() if "Linux version" in line), ""))
        row = []
        for label in LABELS:
            match = re.search(rf"^{label} (\d+)\s*$", output, re.MULTILINE)
            if not match:
                raise RuntimeError(output[-1800:])
            row.append(int(match[1]))
        results["Linux"].append(row)

    for i in range(args.runs):
        for system in (("Linux", "MiniOS") if i % 2 == 0 else ("MiniOS", "Linux")):
            if system == "Linux":
                run_linux()
            else:
                boot((*settings, f"SYSTEM_IMAGE={image}"), "run-command", 30, run_mini, accel)
            print(system, results[system][-1], flush=True)
    print("Median ns/op                  Linux    MiniOS  Linux/MiniOS")
    passed = True
    for i, name in enumerate(LABELS):
        linux_ns, mini_ns = (statistics.median(row[i] for row in samples)
                             for samples in results.values())
        if min(linux_ns, mini_ns) <= 0:
            raise RuntimeError("Invalid elapsed time")
        ratio = linux_ns / mini_ns
        print(f"{name:27} {linux_ns:7.0f}   {mini_ns:7.0f}    {ratio:6.2f}x")
        if i and ratio < args.target:
            passed = False
    print(f"Kernel target {args.target:g}x per workload (excluding malloc):",
          "PASS" if passed else "NOT MET")
    return passed


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--linux", required=True, type=Path, help="AArch64 Linux Image with PL011 and initramfs")
    parser.add_argument("--zig", default=os.getenv("ZIG", "zig"))
    parser.add_argument("--cpus", type=int, default=1, help="Logical CPUs for both machines")
    parser.add_argument("--runs", type=int, default=5)
    parser.add_argument("--target", type=float, default=10, help="Minimum speedup for each kernel workload")
    args = parser.parse_args()
    if args.cpus < 1 or args.runs < 1 or not math.isfinite(args.target) or args.target <= 0:
        parser.error("cpus, runs and target must be positive")
    with tempfile.TemporaryDirectory() as tmp:
        sys.exit(0 if compare(args, Path(tmp)) else 1)
