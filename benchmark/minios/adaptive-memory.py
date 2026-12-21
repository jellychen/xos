"""Exercise the same kernel at different RAM sizes and on sparse physical banks."""

import hashlib
import os
from pathlib import Path
import re
import shlex
import struct
import subprocess
import sys
import tempfile
import time

from smoke import MINIOS, PROMPT, boot, expect_arm64_boot, make


def stamp(path):
    """Record the exact inputs that must stay unchanged between boots."""
    return hashlib.sha256(path.read_bytes()).hexdigest()


def compact(root, pressure, *, module=None):
    """Run a real 192 KiB machine and compare the allocator against the linked footprint."""
    folder = root / "armv6"
    settings = ("ARCH=armv6", f"BUILD={root}")
    initial = ("MEMORY=192K",)
    if pressure:
        config = root / "minimal.lua"
        template = (MINIOS / "xmake.config.lua").read_text()
        if module:
            disabled = re.sub(r"(\b\w+\s*=\s*)true\b", r"\1false", template)
            isolated = re.sub(r"(\bio\s*=\s*\{\s*enabled\s*=\s*)false", r"\1true", disabled)
            config.write_text(re.sub(rf"(\b{module}\s*=\s*)false", r"\1true", isolated))
        else:
            config.write_text(re.sub(r"(\benabled\s*=\s*)true", r"\1false", template))
        settings += (f"MODULE_CONFIG={config}",)
        if module and make(*settings, *initial, "list-modules", capture=True).split() != [module]:
            raise AssertionError(f"expected just the {module} module")
        program = folder / ("thread-reserve.elf" if module == "pty" else "thread-budget.elf")
        # Apply a configuration transition to both halves of the boot image in one
        # make invocation, including on hosts with one-second timestamp resolution.
        make(*settings, *initial, "all", str(program))
        volume = root / "budget.img"
        subprocess.run([sys.executable, MINIOS / "tools/pack-system.py", volume,
                        "--elf", "budget", program], check=True)
        settings += (f"SYSTEM_IMAGE={volume}",)
    make(*settings, *initial, "all")
    kernel = folder / "minios.elf"
    symbols = subprocess.check_output(["llvm-nm", kernel], text=True)
    if pressure:
        # Inspect the dispatcher before link-time inlining can erase the callee's name.
        dispatcher = subprocess.check_output(
            ["llvm-nm", folder / "process/foreground.o"], text=True)
        if (module == "local_sockets") != ("OpenLocalPair" in dispatcher):
            raise AssertionError("compact kernel does not match the requested transport")
        if (module == "pty") != ("OpenPtyDevice" in symbols):
            raise AssertionError("compact kernel does not match the requested line discipline")
    end = int(re.search(r"^(\w+) . __image_end$", symbols, re.M)[1], 16)
    first = (end + 4095) & ~4095
    digest = stamp(kernel)
    profile_name = "sockets" if module == "local_sockets" else (module or pressure)
    print(f"armv6 pressure={profile_name} image end {end} first frame {first} SHA256 {digest}")
    sizes = [("192K", 192 << 10)]
    if module or not pressure:
        sizes.append(("200K", 200 << 10))
    if not pressure:
        sizes.extend([("8M", 8 << 20), ("256M", 256 << 20)])
    for size, memory in sizes:
        pages = (min(memory, 4 << 20) - first + max(0, memory - (5 << 20))) // 4096
        if pages < 4:
            raise AssertionError((size, first))
        samples = []

        def verify(console):
            console.expect(b"MiniOS armv6\r\n" + PROMPT)
            full = f"free pages {pages}/{pages}\r\n".encode()
            console.command(b"mem", full)
            console.command(b"write small checked", b"ok\r\n")
            console.command(b"mem", f"free pages {pages - 1}/{pages}\r\n".encode())
            console.command(b"cat small", b"checked\r\n")
            console.command(b"rm small", b"ok\r\n")
            for _ in range(10):
                start = time.monotonic_ns()
                if pressure:
                    marker = {"pty": 71, "local_sockets": 69, None: 62}[module]
                    console.command(b"run budget", f"user: status {marker}\r\n".encode())
                else:
                    console.command(b"run hello", b"hello from armv6 user mode\r\nuser: status 0\r\n")
                samples.append(time.monotonic_ns() - start)
                console.command(b"mem", full)

        profile = () if memory < 1 << 20 else ("RAM_PROFILE=adaptive",)
        boot((*settings, *profile, f"MEMORY={size}"), "run-command", 15, verify)
        if digest != stamp(kernel):
            raise AssertionError("kernel changed between boots")
        print(f"armv6 {size} pressure={profile_name} pages={pages} PASS console ns {samples}",
              flush=True)


def reserved_tree(root, settings, first):
    """Place an unaligned firmware reservation inside the writable image tail."""
    tree_path = root / "reserved.dtb"
    launch = shlex.split(make(*settings, "run-command", capture=True))
    subprocess.run([*launch, "-machine", f"dumpdtb={tree_path}"], cwd=MINIOS, check=True)
    tree = bytearray(tree_path.read_bytes())
    magic, total, structure, strings, offset = struct.unpack_from(">5I", tree)
    if magic != 0xd00dfeed or not 40 <= offset < structure < strings < total:
        raise AssertionError("unexpected reservation map")
    # Prepend one record, preserving the previous list and its terminator.
    tree[offset:offset] = struct.pack(">QQ", first + 17, 4096)
    # Remove padding from the dump before QEMU expands a supplied tree at boot.
    used = strings + struct.unpack_from(">I", tree, 32)[0] + 16
    struct.pack_into(">III", tree, 4, used, structure + 16, strings + 16)
    tree_path.write_bytes(tree[:used])
    return ["-dtb", str(tree_path)]


def reserve(root):
    """Check the 8 MiB allocator against the linker and the firmware's first reserved byte."""
    folder = root / "arm64"
    settings = ("ARCH=arm64", f"BUILD={root}", "MEMORY=8M", "GIC=3")
    program = folder / "thread-reserve.elf"
    make(*settings, "all", str(program))
    volume = root / "reserve.img"
    subprocess.run([sys.executable, MINIOS / "tools/pack-system.py", volume, "--base",
                    folder / "system.img", "--elf", "reserve", program], check=True)
    kernel = folder / "minios.elf"
    symbols = subprocess.check_output(["llvm-nm", kernel], text=True)
    end = int(re.search(r"^(\w+) . __image_end$", symbols, re.M)[1], 16)
    start = (end + 4095) & ~4095
    boundary = 0x40400000
    total = (boundary - start) // 4096
    clipped = 19
    digest = stamp(kernel)
    print(f"arm64 reserve start={start:#x} pages={total} SHA256 {digest} volume {stamp(volume)}")
    for cores in (1, 4):
        args = (*settings, f"SYSTEM_IMAGE={volume}", f"SMP={cores}")
        counts = []
        for removed in (0, clipped):
            options = reserved_tree(root, args, boundary - 4096 * removed) if removed else []
            samples = []
            remaining = []

            def verify(console):
                expect_arm64_boot(console, False)
                console.command(b"cpus", f"online cpus {cores}\r\n".encode())
                for _ in range(3):
                    console.send(b"sh\r")
                    console.expect(b"sh\r\nsh$ ")
                    start_time = time.monotonic_ns()
                    console.send(b"exec reserve\r")
                    console.expect(b"exec reserve\r\nreserve ")
                    remaining.append(int(console.line()))
                    console.expect(b"posix: status 18176, timer preemptions ")
                    console.line()
                    console.expect(PROMPT)
                    samples.append(time.monotonic_ns() - start_time)

            boot(args, "run-command", 30, verify, options)
            if stamp(kernel) != digest or len(set(remaining)) != 1 or not 4 <= remaining[0] < total - removed:
                raise AssertionError((cores, removed, remaining))
            counts.append(remaining[0])
            print(f"arm64 SMP={cores} reserve clipped={removed} writable={remaining[0]} "
                  f"PTY rollback PASS batch ns {samples}", flush=True)
        if counts[0] - counts[1] != clipped:
            raise AssertionError(("reservation did not bound the frame pool", cores, counts))


def sparse_tree(root, settings):
    """Supply a real QEMU DIMM at 2 TiB and describe it in the boot device tree."""
    firmware = root / "blank.bin"
    # QEMU exposes the DIMM controller with firmware present. The ELF loader sets the PC.
    firmware.write_bytes(bytes(4096))
    address = 2 << 40
    extra = ["-machine", "acpi=on", "-bios", str(firmware),
             "-object", "memory-backend-ram,size=16M,id=bank",
             "-device", f"pc-dimm,memdev=bank,addr={address:#x}"]
    path = root / "sparse.dtb"
    launch = shlex.split(make(*settings, "run-command", capture=True))
    subprocess.run([*launch, *extra, "-machine", f"dumpdtb={path}"], cwd=MINIOS, check=True)
    tree = bytearray(path.read_bytes())
    magic, _, _, strings, _, _, _, _, length, _ = struct.unpack_from(">10I", tree)
    if magic != 0xd00dfeed or tree.count(b"memory@40000000\0") != 1:
        raise AssertionError("unexpected virt memory description")

    def field(key, value):
        offset = tree.index(key + b"\0", strings, strings + length) - strings
        return struct.pack(">III", 3, len(value), offset) + value + bytes(-len(value) % 4)

    # Firmware describes only the boot bank. Match the second tuple to the actual DIMM.
    node = (struct.pack(">I", 1) + b"bank@20000000000\0\0\0\0" +
            field(b"reg", struct.pack(">QQ", address, 16 << 20)) +
            field(b"device_type", b"memory\0") + struct.pack(">I", 2))
    position = tree.index(b"memory@40000000\0") - 4
    if struct.unpack_from(">I", tree, position)[0] != 1:
        raise AssertionError("invalid FDT node")
    tree[position:position] = node
    for offset in (12, 36):
        struct.pack_into(">I", tree, offset, struct.unpack_from(">I", tree, offset)[0] + len(node))
    total = strings + length + len(node)
    struct.pack_into(">I", tree, 4, total)
    path.write_bytes(tree[:total])
    return [*extra, "-dtb", str(path)]


def high(root):
    """Compare bank capacity and actual high page reuse on both translation layouts."""
    settings = ("ARCH=arm64", f"BUILD={root}", "SMP=1")
    folder = root / "arm64"
    program = folder / "thread-bank.elf"
    make(*settings, "all", str(program))
    volume = root / "bank.img"
    subprocess.run([sys.executable, MINIOS / "tools/pack-system.py", volume, "--base",
                    folder / "system.img", "--elf", "bank", program], check=True)
    kernel = folder / "minios.elf"
    digest = stamp(kernel)
    print(f"arm64 kernel SHA256 {digest} volume SHA256 {stamp(volume)}")
    for size, memory, pages, peak in (("128M", 128, 0, 0), ("1536M", 1536, 130944, 2559),
                                      ("6G", 6144, 785664, 7167),
                                      ("128M,slots=1,maxmem=2049G", 128, 4092, 2097167)):
        for cores in (1, 4):
            sparse = "slots" in size
            cpu = "max" if sparse else "cortex-a53"
            args = (*settings, f"SYSTEM_IMAGE={volume}", f"SMP={cores}", f"MEMORY={size}",
                    f"ARM64_CPU={cpu}")
            options = sparse_tree(root, args) if sparse else []
            samples = []

            def verify(console):
                expect_arm64_boot(console, False)
                console.command(b"cpus", f"online cpus {cores}\r\n".encode())
                prefix = f"ram MiB {memory} high pages {pages} live 0 highest MiB "
                console.command(b"ram", (prefix + "0\r\n").encode())
                for _ in range(5):
                    console.send(b"sh\r")
                    console.expect(b"sh\r\nsh$ ")
                    console.send(b"exec bank\r")
                    console.expect(b"exec bank\r\nbank ")
                    elapsed = int(console.line(), 16)
                    result = console.line()
                    if not result.startswith(b"posix: status 16128,") or elapsed <= 0:
                        raise AssertionError((result, elapsed))
                    samples.append(elapsed)
                    console.expect(PROMPT)
                    console.command(b"ram", (prefix + str(peak) + "\r\n").encode())

            boot(args, "run-command", 30, verify, options)
            if stamp(kernel) != digest:
                raise AssertionError("kernel changed between boots")
            print(f"arm64 SMP={cores} boot MiB={memory} sparse={sparse} high pages={pages} "
                  f"highest MiB={peak} live=0 PASS batch ns {samples}", flush=True)


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="minios-ram-") as directory:
        root = Path(directory).resolve()
        binary = root / "geometry"
        subprocess.run([*shlex.split(os.environ.get("HOST_CXX", "c++")), "-std=c++20",
                        "-Wall", "-Wextra", "-Werror", "-I", MINIOS,
                        Path(__file__).with_name("ram-geometry.cc"), "-o", binary], check=True)
        subprocess.run([binary], check=True)
        compact(root, False)
        compact(root, True)
        compact(root, True, module="local_sockets")
        compact(root, True, module="pty")
        reserve(root)
        high(root)
