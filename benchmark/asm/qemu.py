"""Run real encoder output in small static Linux executables under QEMU user mode."""

import argparse
import concurrent.futures
import os
import shutil
from pathlib import Path
import struct
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
ARCH = ROOT / "components/asm/arch"
EXPECTED = (42, 28, 3, 39, 36, 45)


def words(*values, endian="<", width=4):
    """Pack the Linux caller independently of the encoder under test."""
    return struct.pack(endian + ("I" if width == 4 else "H") * len(values), *values)


def caller(cpu):
    """Set up (35, 7), call the generated function and exit with its result."""
    # QEMU binary, ELF machine, address bits, byte order, instruction width,
    # ELF flags, and a freestanding Linux caller immediately preceding the function.
    if cpu == "x86":
        return "i386", 3, 32, "<", 1, 0, bytes.fromhex("6a07 6a23 e809000000 89c3 b801000000 cd80")
    if cpu == "x86-64":
        return "x86_64", 62, 64, "<", 1, 0, bytes.fromhex("bf23000000 be07000000 e809000000 89c7 b83c000000 0f05")
    if cpu == "arm64":
        return "aarch64", 183, 64, "<", 4, 0, words(0x52800460,0x528000e1,0x94000003,0xd2800ba8,0xd4000001)
    if cpu == "arm":
        return "arm", 40, 32, "<", 4, 0x5000000, words(0xe3a00023,0xe3a01007,0xeb000001,0xe3a07001,0xef000000)
    if cpu == "thumb":
        return "arm", 40, 32, "<", 2, 0x5000000, words(0x2023,0x2107,0xf000,0xf802,0x2701,0xdf00,width=2)
    if cpu.startswith("riscv"):
        return cpu, 243, int(cpu[-2:]), "<", 4, 0, words(0x02300513,0x00700593,0x00c000ef,0x05d00893,0x73)
    if cpu == "loongarch64":
        return "loongarch64", 258, 64, "<", 4, 0x43, words(0x02808c04,0x02801c05,0x54000c00,0x0281740b,0x002b0000)
    if cpu.startswith("mips"):
        wide = cpu.endswith("64")
        return ("mips64el" if wide else "mipsel"), 8, int(cpu[-2:]), "<", 4, (0x80000000 if wide else 0x70001000), words(
            0x24040023,0x24050007,0x04110004,0,0x00402025,0x24020000+(5058 if wide else 4001),0xc)
    if cpu.startswith("powerpc"):
        wide = cpu.endswith("64")
        order = "<" if wide else ">"
        return ("ppc64le" if wide else "ppc"), (21 if wide else 20), int(cpu[-2:]), order, 4, (2 if wide else 0), words(
            0x38600023,0x38800007,0x4800000d,0x38000001,0x44000002,endian=order)
    if cpu.startswith("sparc"):
        wide = cpu.endswith("64")
        return ("sparc64" if wide else "sparc"), (43 if wide else 2), int(cpu[-2:]), ">", 4, 0, words(
            0x90102023,0x92102007,0x40000004,0x01000000,0x82102001,0x91d0206d if wide else 0x91d02010,endian=">")
    if cpu == "m68k":
        return cpu, 4, 32, ">", 2, 0, bytes.fromhex("2f3c00000007 2f3c00000023 6106 2200 7001 4e40")
    if cpu == "s390x":
        return cpu, 22, 64, ">", 1, 0, bytes.fromhex("a7290023 a7390007 a7e50003 0a01")
    if cpu == "alpha64":
        return "alpha", 0x9026, 64, "<", 4, 0, words(0x221f0023,0x223f0007,0xd3400003,0x44000410,0x201f0001,0x83)
    raise ValueError(f"No QEMU case for {cpu}")


def probe(cpu):
    """Guest ABI probe stores the third helper parameter at frame slot two."""
    if cpu == "x86":
        return bytes.fromhex("8b442404 8b54240c 895010 8b542410 895014 c3")
    if cpu == "x86-64":
        return bytes.fromhex("48895710 c3")
    if cpu == "arm64":
        return words(0xf9000802,0xd65f03c0)
    if cpu == "arm":
        return words(0xe5802010,0xe5803014,0xe12fff1e)
    if cpu == "thumb":
        return words(0x6102,0x6143,0x4770,width=2)
    if cpu == "riscv64":
        return words(0x00c53823,0x8067)
    if cpu == "riscv32":
        return words(0x00c52823,0x00d52a23,0x8067)
    if cpu == "loongarch64":
        return words(0x29c04086,0x4c000020)
    if cpu == "mips64":
        return words(0xfc860010,0x03e00009,0)
    if cpu == "mips32":
        return words(0xac860010,0xac870014,0x03e00009,0)
    if cpu == "powerpc64":
        return words(0xf8a30010,0x4e800020)
    if cpu == "powerpc32":
        return words(0x90a30010,0x90c30014,0x4e800020,endian=">")
    if cpu == "alpha64":
        return words(0xb6500010,0x6bfa8001)
    if cpu == "sparc64":
        return words(0xd4722010,0x81c3e008,0x01000000,endian=">")
    if cpu == "sparc32":
        return words(0xd4222010,0xd6222014,0x81c3e008,0x01000000,endian=">")
    if cpu == "s390x":
        return bytes.fromhex("e34020100024 07fe")
    if cpu == "m68k":
        return bytes.fromhex("206f0004 216f000c0010 216f00100014 4e75")
    raise ValueError(cpu)


def elf(cpu, body, function=False, helper=False):
    """Wrap one generated function in a single read-execute ELF load segment."""
    emulator, machine, bits, order, width, flags, start = caller(cpu)
    # Big-endian 32-bit ABIs return the low half of a 64-bit result in the second register.
    if function and cpu == "powerpc32":
        start = words(0x38600023,0x38800007,0x48000011,0x7c832378,0x38000001,0x44000002,endian=">")
    if function and cpu == "sparc32":
        start = words(0x90102023,0x92102007,0x40000005,0x01000000,0x90100009,0x82102001,0x91d02010,endian=">")
    if function and cpu=="m68k":
        start = bytes.fromhex("2f3c00000007 2f3c00000023 6104 7001 4e40")
    if (order == "<") != (sys.byteorder == "little"):
        body = b"".join(body[i:i+width][::-1] for i in range(0, len(body), width))
    wide = bits == 64
    base = 0x400000
    entry = base + 4096 + int(cpu == "thumb")
    ident = b"\x7fELF" + bytes([2 if wide else 1, 1 if order == "<" else 2, 1]) + bytes(9)
    if helper:
        assert len(start) + len(body) <= 8192
        body = body.ljust(8192-len(start), b"\0")+probe(cpu)
    size = 4096 + len(start) + len(body)
    header = struct.pack(order+"HHI", 2, machine, 1)
    if wide:
        header += struct.pack(order+"QQQI6H", entry,64,0,flags,64,56,1,0,0,0)
        segment = struct.pack(order+"II6Q",1,5,0,base,base,size,size,65536)
    else:
        header += struct.pack(order+"III I6H", entry,52,0,flags,52,32,1,0,0,0)
        segment = struct.pack(order+"8I",1,0,base,base,size,size,5,65536)
    return emulator, (ident+header+segment).ljust(4096,b"\0")+start+body


def generate(cpu, directory, objects):
    """Build each actual C++ encoder independently on the host."""
    tool = directory / ("emit-" + cpu)
    subprocess.run([os.getenv("CXX","c++"),"-std=c++20","-I",str(ROOT/"components"),
                    "-include",str(ARCH/cpu/"encode.h"),str(Path(__file__).with_name("emit.cc")),
                    "-o",str(tool)], check=True)
    data = subprocess.check_output([tool])
    tool.unlink()
    lines = []
    for index, expected in enumerate(EXPECTED):
        count = data[0]
        emulator, image = elf(cpu, data[1:count+1])
        data = data[1+count:]
        name = f"{cpu}-{index}"
        (directory/name).write_bytes(image)
        (directory/name).chmod(0o755)
        lines.append(f'qemu-{emulator} ./{name}; check {name} {expected} $?')
    if data:
        raise ValueError(cpu)
    encoder = ARCH/cpu/"function.h"
    if encoder.exists():
        subprocess.run([os.getenv("CXX","c++"),"-std=c++20","-I",str(ROOT/"components"),
                        *(["-DXOS_TEST_THUMB"] if cpu=="thumb" else []),"-DResolve=ResolveGuest", "-include",str(encoder),
                        str(Path(__file__).with_name("emit-function.cc")), *objects,
                        "-o",str(tool)],check=True)
        extra = subprocess.check_output([tool,"probe"])
        emulator, image = elf(cpu,extra,True,True)
        name = f"{cpu}-helper"
        (directory/name).write_bytes(image)
        (directory/name).chmod(0o755)
        lines.append(f'qemu-{emulator} ./{name}; check {name} 42 $?')
        for tier in (1, 2, 3):
            optimized = subprocess.check_output([tool, str(tier)])
            emulator, image = elf(cpu, optimized, True)
            name = f"{cpu}-opt{tier}"
            (directory/name).write_bytes(image)
            (directory/name).chmod(0o755)
            lines.append(f'qemu-{emulator} ./{name}; check {name} 42 $?')
        body = subprocess.check_output([tool])
        tool.unlink()
        emulator, image = elf(cpu,body,True)
        name = f"{cpu}-function"
        (directory/name).write_bytes(image)
        (directory/name).chmod(0o755)
        lines.append(f'qemu-{emulator} ./{name}; check {name} 42 $?')
    return lines


def run(directory, export, full):
    """Fail the run when any emulator is missing or any result differs."""
    cpus = sorted(p.name for p in ARCH.iterdir() if p.is_dir() and p.name != "unsupported")
    script = ['#!/bin/sh','cd "$(dirname "$0")" || exit 1','fail=0',
              'check() { if [ "$2" != "$3" ]; then echo "FAIL $1 expected $2 got $3"; fail=1; else echo "PASS $1"; fi; }']
    # Compile the portable passes once. The guest-only helper must remain separate
    # from the host evaluator used to fold constants during optimization.
    with tempfile.TemporaryDirectory() as scratch:
        sources = [ARCH.parent / name for name in
                   ("asm.cc", "compiler.cc", "operation.cc", "platform.cc")]
        sources.extend(sorted((ARCH.parent / "opt").glob("*.cc")))
        subprocess.run([os.getenv("CXX", "c++"), "-std=c++20", "-DXOS_ASM_STUB", "-c",
                        *sources], cwd=scratch, check=True)
        objects = sorted(Path(scratch).glob("*.o"))
        with concurrent.futures.ThreadPoolExecutor(4) as pool:
            for lines in pool.map(lambda cpu: generate(cpu, directory, objects), cpus):
                script.extend(lines)
    if full:
        binaries = sorted(full.glob("full-*"))
        if not binaries:
            raise SystemExit("No static compiler test executables in --full-dir")
        binaries.extend(sorted(full.glob("random-*")))
        binaries.extend(sorted(full.glob("host-*")))
        for binary in binaries:
            cpu = binary.name.split("-", 1)[1]
            if cpu not in cpus:
                raise SystemExit(f"Unknown full ABI target {cpu}")
            emulator = "sparc32plus" if cpu == "sparc32" else caller(cpu)[0]
            target = directory / binary.name
            if target.resolve() != binary.resolve():
                shutil.copyfile(binary, target)
                target.chmod(0o755)
            script.append(f'qemu-{emulator} ./{binary.name} require-native; check {binary.name} 0 $?')
    script.append('exit "$fail"')
    path = directory/"run.sh"
    path.write_text("\n".join(script)+"\n")
    if not export:
        subprocess.run(["sh",str(path)],check=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--export",type=Path,help="Write a suite for execution on a separate Linux host")
    parser.add_argument("--full-dir",type=Path,help="Also run static Linux tests named full-<cpu>, random-<cpu> and host-<cpu>")
    args = parser.parse_args()
    if args.export:
        args.export.mkdir(parents=True,exist_ok=True)
        run(args.export,True,args.full_dir)
    else:
        with tempfile.TemporaryDirectory() as temp:
            run(Path(temp),False,args.full_dir)
