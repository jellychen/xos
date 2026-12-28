"""Cross-build paired LLVM and asm kernels and run them inside an ARM64 Linux VM."""

import argparse
import csv
import os
from pathlib import Path
import re
import statistics
import struct
import subprocess
import sys
import tempfile

from qemu import ARCH, ROOT, caller, elf

TARGETS = {
    "arm64": "aarch64-linux-musl", "x86-64": "x86_64-linux-musl",
    "x86": "x86-linux-musl", "arm": "arm-linux-musleabihf",
    "thumb": "thumb-linux-musleabihf", "riscv32": "riscv32-linux-musl",
    "riscv64": "riscv64-linux-musl", "loongarch64": "loongarch64-linux-musl",
    "mips32": "mipsel-linux-musleabihf", "mips64": "mips64el-linux-muslabi64",
    "powerpc32": "powerpc-linux-musleabihf", "powerpc64": "powerpc64le-linux-musl",
    "s390x": "s390x-linux-musl", "sparc32": "sparc", "sparc64": "sparcv9",
}


def sparc_text(path):
    """Extract one big-endian ELF entry, rejecting anything that needs a linker."""
    data = path.read_bytes()
    wide = data[4] == 2
    fmt = ">IIQQQQIIQQ" if wide else ">10I"
    offset = struct.unpack_from(">Q" if wide else ">I", data, 40 if wide else 32)[0]
    size, count, strings = struct.unpack_from(">HHH", data, 58 if wide else 46)
    headers = [struct.unpack_from(fmt, data, offset + i * size) for i in range(count)]
    sections = {}
    for name, _, _, _, pos, length, *_ in headers:
        key = data[headers[strings][4] + name:].split(b"\0")[0]
        sections[key] = data[pos:pos + length]
    if b".rela.text" in sections or b".rel.text" in sections:
        raise ValueError("Unexpected relocations in freestanding code")
    return sections[b".text"]


def build_sparc(args, cpu, sources, paths):
    """Package Clang and asm functions at fixed guest addresses without libc."""
    with tempfile.TemporaryDirectory() as work:
        tool = Path(work) / "export"
        obj = Path(work) / "kernel.o"
        subprocess.run([os.environ.get("CXX", "c++"), "-std=c++20", "-DXOS_ASM_STUB",
                        f"-DXOS_BENCH_SPARC={cpu[-2:]}", *sources, "-o", tool], check=True)
        for loop, path in enumerate(paths):
            cmd = [args.zig, "clang", "-target", TARGETS[cpu] + "-unknown-linux-gnu",
                   "-ffreestanding", "-fno-pic", "-fno-stack-protector", "-c",
                   Path(__file__).with_name("sparc-performance.c"), "-o", obj]
            if args.stress:
                cmd.append("-DXOS_ASM_STRESS=100")
            if cpu == "sparc32":
                cmd.append("-mcpu=v8")
            if loop:
                cmd.append("-DLOOP")
            subprocess.run([*cmd, "-O1", "-msoft-float"], check=True)
            driver = sparc_text(obj)
            subprocess.run([*cmd, "-O3", "-DREFERENCE"], check=True)
            reference = sparc_text(obj)
            code = subprocess.check_output([tool, "loop"] if loop else [tool])
            if sys.byteorder == "little":
                code = b"".join(code[i:i+4][::-1] for i in range(0, len(code), 4))
            if len(driver) > 8192 or len(code) > 4096:
                raise ValueError("SPARC entry too large")
            body = driver.ljust(8192, b"\0") + code.ljust(4096, b"\0") + reference
            _, image = elf(cpu, bytes(len(body) - len(caller(cpu)[-1])))
            path.write_bytes(image[:4096] + body)


def build_sparc_opcodes(args, cpu, sources, path):
    """Use the Debian GCC 14 multilib runtime with Clang-generated SPARC V9 objects."""
    base = args.sparc_sysroot / "usr/sparc64-linux-gnu"
    cpp = base / "include/c++/14"
    gcc = args.sparc_sysroot / "usr/lib/gcc-cross/sparc64-linux-gnu/14"
    bits = cpp / "sparc64-linux-gnu"
    lib = base / "lib"
    if cpu == "sparc32":
        bits, gcc, lib = bits / "32", gcc / "32", base / "lib32"
    cmd = [args.zig, "clang", "-target", TARGETS[cpu] + "-linux-gnu", "-mcpu=v9",
           "-fno-pic", "-fno-pie", "-std=c++20", "-O3", "-fno-exceptions", "-fno-rtti",
           "-ffp-contract=off", "-DXOS_ASM_GUEST_OPCODES", "-nostdinc++",
           "--sysroot=" + str(args.sparc_sysroot), "-I", ROOT / "components"]
    if args.simd:
        cmd.append("-DXOS_ASM_SIMD_ONLY")
    if args.random:
        cmd.append("-DXOS_ASM_VERIFY_PASSES")
    for include in (cpp, bits, cpp / "backward", args.clang_include, base / "include"):
        if include:
            cmd.extend(["-isystem", include])
    with tempfile.TemporaryDirectory() as work:
        objects = []
        for source in sources:
            obj = Path(work) / (source.stem + ".o")
            subprocess.run([*cmd, "-c", source, "-o", obj], check=True)
            objects.append(obj)
        subprocess.run([args.sparc_ld, "-m", "elf" + cpu[-2:] + "_sparc", "-static", "-s",
                        "--gc-sections", "-o", path, "-L", lib, "-L", gcc,
                        lib / "crt1.o", lib / "crti.o", gcc / "crtbeginT.o", *objects,
                        "--start-group", "-lstdc++", "-lm", "-latomic", "-lgcc", "-lgcc_eh",
                        "-lc", "--end-group", gcc / "crtend.o", lib / "crtn.o"], check=True)


def build(args, cpu):
    """Build a static guest test or an independent Clang -O3 performance baseline."""
    if args.random:
        tests = ("random.cc", "random-program.cc")
    elif args.packed:
        tests = ("packed.cc",)
    elif args.opcodes:
        tests = ("llvm-opcodes.cc",)
    else:
        tests = ("llvm-performance.cc",)
    sources = [*(ARCH.parent / (name + ".cc") for name in ("asm", "compiler", "operation", "platform")),
               *sorted((ARCH.parent / "opt").glob("*.cc")),
               *(Path(__file__).with_name(test) for test in tests)]
    sparc = cpu.startswith("sparc")
    paths = [args.output / ("perf-" + cpu + suffix)
             for suffix in (("-mix", "-loop") if sparc and not args.cpp_guest else ("",))]
    if not args.reuse:
        if sparc and args.cpp_guest:
            build_sparc_opcodes(args, cpu, sources, paths[0])
        elif sparc:
            build_sparc(args, cpu, ["-I", ROOT / "components", *sources], paths)
        else:
            cmd = [args.zig, "c++", "-target", TARGETS[cpu], "-std=c++20", "-O3",
                   "-static", "-s", "-ffp-contract=off", "-fno-exceptions", "-fno-rtti"]
            if args.stress:
                cmd.append("-DXOS_ASM_STRESS=100")
            if args.opcodes or args.packed:
                cmd.append("-DXOS_ASM_GUEST_OPCODES")
            if args.simd:
                cmd.append("-DXOS_ASM_SIMD_ONLY")
            if args.random:
                cmd.append("-DXOS_ASM_VERIFY_PASSES")
            if cpu in ("arm", "thumb"):
                cmd.append("-mcpu=cortex_a15")
            subprocess.run([*cmd, "-I", ROOT / "components", *sources, "-o", paths[0]], check=True)
    return paths


def archive(files, output):
    """Write a newc initramfs with only the VM init, emulators and test binaries."""
    entries = [("dev", 0o40755, None), ("dev/console", 0o20600, None),
               ("proc", 0o40555, None), ("tmp", 0o41777, None)]
    entries.extend((name, 0o100755, path) for name, path in files.items())
    entries.append(("TRAILER!!!", 0, None))
    with output.open("wb") as stream:
        for i, (name, mode, path) in enumerate(entries, 1):
            data = path.read_bytes() if path else b""
            console = int(name == "dev/console")
            fields = (i, mode, 0, 0, 1, 0, len(data), 0, 0, 5 * console, console, len(name)+1, 0)
            stream.write(("070701" + "".join(f"{x:08x}" for x in fields) + name + "\0").encode())
            stream.write(bytes(-stream.tell() % 4))
            stream.write(data)
            stream.write(bytes(-stream.tell() % 4))
        stream.write(bytes(-stream.tell() % 512))


def opcode_rows(output, batch, simd=False, check=False, require_direct=False):
    """Match every measured ID to the public enum, even when running cached binaries."""
    names = re.findall(r"^\s+([A-Z][A-Z0-9_]+),", (ARCH.parent / "opcode.h").read_text(), re.M)
    first = names.index("V_COPY") if simd else 0
    names = names[first:]
    n = len(names)
    checks = 128 if check else 12800
    summary = f"{n}/{n} opcodes x {checks} inputs x 4 levels, {n * checks * 4} comparisons passed"
    rows = []
    for part, (cpu, path) in zip(output.split("RUN ")[1:], batch):
        if not part.startswith(path.name + "\n") or summary not in part:
            raise SystemExit(f"{cpu}: incomplete opcode checks")
        if check:
            continue
        samples = re.findall(r"^(\d+),(\d+),([\d.]+),([\d.]+),([\d.]+),(\d+)$", part, re.M)
        if [int(row[0]) for row in samples] != list(range(first, first + n)):
            raise SystemExit(f"{cpu}: incomplete opcode checks or timings")
        if require_direct:
            calls = [name for name, row in zip(names, samples) if name.startswith("V_") and int(row[-1])]
            if calls:
                raise SystemExit(f"{cpu}: vector programs using helpers: {', '.join(calls)}")
        rows.extend((cpu, row[0], name, *row[1:]) for name, row in zip(names, samples))
    if not n or (not check and len(rows) != n * len(batch)):
        raise SystemExit("Missing opcode coverage result")
    return rows


def run(args, work, init, batch):
    """Boot one TCG vCPU. Treat a missing completion record as a failure."""
    files = {"init": init}
    commands = []
    for cpu, path in batch:
        emulator = "qemu-" + caller(cpu)[0]
        if args.cpp_guest and cpu == "sparc32":
            emulator = "qemu-sparc32plus"
        if cpu != "arm64":
            files[emulator] = args.user_dir / emulator
        files[path.name] = path
        commands.append(emulator + "/" + path.name)
    disk = work / "initrd"
    archive(files, disk)
    cmd = [args.system, "-machine", "virt,gic-version=3", "-cpu", "max", "-accel", "tcg",
           "-m", "384", "-smp", "1", "-nodefaults", "-nographic", "-serial", "stdio",
           "-no-reboot", "-kernel", args.kernel, "-initrd", disk, "-append",
           "console=ttyAMA0 rdinit=/init quiet panic=-1 nokaslr -- " + " ".join(commands)]
    if args.icount:
        cmd.extend(["-icount", "shift=0,sleep=off"])
    output = subprocess.check_output(cmd, text=True, timeout=1800 if args.stress or args.opcodes else 480)
    print(output, flush=True)
    if "DONE errors=0" not in output or output.count("RUN perf-") != len(batch):
        raise SystemExit("Guest failed or did not complete the suite")
    if args.random:
        for (cpu, path), block in zip(batch, output.split("RUN ")[1:], strict=True):
            summary = re.search(r"^first=0 programs=(\d+) opcodes=(\d+)/(\d+) native=(\d+)$",
                                block, re.M)
            if not block.startswith(path.name + "\n") or not summary:
                raise SystemExit(f"{cpu}: missing randomized program results")
            count, covered, total, native = map(int, summary.groups())
            if count < 4096 or covered != total or native != count * 4:
                raise SystemExit(f"{cpu}: incomplete randomized native coverage")
        return []
    if args.packed:
        rows = []
        for (cpu, path), block in zip(batch, output.split("RUN ")[1:], strict=True):
            sample = re.search(r"scalar_bytes=(\d+) packed_bytes=(\d+) scalar_ns=([\d.]+) "
                               r"packed_ns=([\d.]+) clang_ns=([\d.]+)", block)
            if not block.startswith(path.name + "\n") or not sample or not all(
                    float(value) > 0 for value in sample.groups()):
                raise SystemExit(f"{cpu}: missing or invalid packing measurements")
            rows.append((cpu, *sample.groups()))
        return rows
    if args.opcodes:
        return opcode_rows(output, batch, args.simd, args.check, args.require_direct)
    if args.stress and output.count("scale=100 checks=12800") != sum(
            not cpu.startswith("sparc") for cpu, _ in batch):
        raise SystemExit("Stress mode missing in a guest binary")
    for part in output.split("RUN perf-sparc")[1:]:
        sample = part.split("RUN ")[0]
        times = [[int(x, 16) for x in re.findall(rf"^T{side} ([0-9a-f]+)$", sample, re.M)]
                 for side in range(2)]
        if [len(t) for t in times] != [7, 7]:
            raise SystemExit("Incomplete SPARC measurements")
        jit, llvm = map(statistics.median, times)
        print(f"sparc{sample.splitlines()[0]} ratio={jit / llvm:.3f}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    parser.add_argument("--zig", default="zig")
    parser.add_argument("--system", default="qemu-system-aarch64")
    parser.add_argument("--kernel", type=Path, required=True, help="Uncompressed ARM64 Linux Image")
    parser.add_argument("--user-dir", type=Path, required=True, help="Static ARM64 qemu-user binaries")
    parser.add_argument("--cpu", action="append", choices=sorted(TARGETS))
    parser.add_argument("--csv", type=Path, help="Write validated opcode or packing results to CSV")
    parser.add_argument("--sparc-sysroot", type=Path, help="Debian SPARC GCC 14 multilib sysroot")
    parser.add_argument("--sparc-ld", default="sparc64-linux-gnu-ld")
    parser.add_argument("--clang-include", type=Path, help="Zig lib/include for SPARC Clang")
    modes = parser.add_mutually_exclusive_group()
    modes.add_argument("--random", action="store_true", help="Verify randomized programs after each ASM pass")
    modes.add_argument("--packed", action="store_true", help="Compare scalar and packed four-word additions")
    modes.add_argument("--opcodes", action="store_true", help="Check and time each opcode on Linux C++ targets")
    modes.add_argument("--simd", action="store_true", help="Check vector aliases and time all vector opcodes")
    modes.add_argument("--stress", action="store_true", help="100 times the checks and timed calls")
    parser.add_argument("--check", action="store_true", help="Check 128 samples per opcode without timing")
    parser.add_argument("--require-direct", action="store_true", help="Fail on vector helper call sites")
    parser.add_argument("--reuse", action="store_true", help="Use previously built binaries")
    parser.add_argument("--icount", action="store_true", help="Use virtual ticks, not wall time")
    args = parser.parse_args()
    args.opcodes = args.opcodes or args.simd
    args.cpp_guest = args.opcodes or args.packed or args.random
    if args.check and (not args.opcodes or args.csv):
        parser.error("--check needs --opcodes or --simd without --csv")
    if args.require_direct and (not args.opcodes or args.check):
        parser.error("--require-direct needs timed --opcodes or --simd")
    if args.csv and not (args.opcodes or args.packed):
        parser.error("--csv requires --opcodes, --simd or --packed")
    if args.random:
        args.output = args.output / "random"
    if args.stress:
        args.output = args.output / "stress100"
    if args.packed:
        args.output = args.output / "packed"
    if args.opcodes:
        args.output = args.output / ("simd" if args.simd else "opcodes")
    args.output.mkdir(parents=True, exist_ok=True)
    cpus = args.cpu or list(TARGETS)
    if args.cpp_guest and not (args.sparc_sysroot or args.reuse) and any(
            cpu.startswith("sparc") for cpu in cpus):
        parser.error("SPARC C++ testing needs --sparc-sysroot or prebuilt binaries")
    with tempfile.TemporaryDirectory() as temp:
        work = Path(temp)
        init = work / "init"
        flags = ["-DXOS_ASM_GUEST_CHECK"] if args.check else []
        subprocess.run([args.zig, "cc", "-target", "aarch64-linux-musl", "-static", "-O2", *flags,
                        "-s", Path(__file__).with_name("qemu-init.c"), "-o", init], check=True)
        print("Virtual ticks (outer ARM64 instructions)" if args.icount else "Guest wall time")
        rows = []
        for i in range(0, len(cpus), 4):
            cases = []
            for cpu in cpus[i:i+4]:
                print("Preparing", cpu, flush=True)
                cases.extend((cpu, path) for path in build(args, cpu))
            rows.extend(run(args, work, init, cases) or [])
        if args.csv:
            with args.csv.open("w", newline="") as out:
                writer = csv.writer(out, lineterminator="\n")
                if args.packed:
                    writer.writerow(("cpu", "scalar_bytes", "packed_bytes", "scalar_ns", "packed_ns", "clang_ns"))
                else:
                    writer.writerow(("cpu", "id", "opcode", "bytes", "asm_ns", "llvm_ns", "ratio", "helper_calls"))
                writer.writerows(rows)


if __name__ == "__main__":
    main()
