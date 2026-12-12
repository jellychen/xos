#!/usr/bin/env python3
"""Exercise each MiniOS image over the QEMU serial console."""

import argparse
import hashlib
import os
from pathlib import Path
import select
import shlex
import signal
import socket
import subprocess
import struct
import sys
import tempfile
import time

from python_runtime import check_micropython
from desktop import check_desktop
from hotplug import check_hotplug, check_rebind


MINIOS = Path(__file__).resolve().parents[2] / "components" / "minios"
PROMPT = b"mini> "
PTY_REPORT = b"pty: allocation, isolation, termios, window signal and hangup OK\r\n"
POSIX_READY_REPORT = (b"posix-ready: mutexes, condition variables, semaphores, "
                      b"detach and spawn attributes OK\r\n")
TASK_CAPACITY_REPORT = b"task-capacity: concurrent tasks and resource recovery OK\r\n"
SCHEDULE_REPORT = b"schedule: inherited priority, preemption and round robin OK\r\n"
SCHEDULE_CLOCK = ("-icount", "shift=0,align=off,sleep=off")


def make(*arguments, capture=False):
    """Run the standalone kernel build or query its emulator command."""
    return subprocess.run(
        ["make", "--no-print-directory", "-s", *arguments],
        cwd=MINIOS,
        check=True,
        text=True,
        stdout=subprocess.PIPE if capture else None,
    ).stdout


class Console:
    """Reads exact serial responses without assuming a terminal or line buffering."""

    def __init__(self, process, timeout):
        self.process = process
        self.timeout = timeout
        self.pending = bytearray()

    def receive(self, deadline, expected):
        """Read another chunk or report the bytes observed before EOF or timeout."""
        remaining = max(0, deadline - time.monotonic())
        ready, _, _ = select.select([self.process.stdout], [], [], remaining)
        if not ready:
            raise AssertionError(f"Timed out waiting for {expected!r}, got {self.pending!r}")
        chunk = os.read(self.process.stdout.fileno(), 4096)
        if not chunk:
            raise AssertionError(f"QEMU closed the console, got {self.pending!r}")
        self.pending.extend(chunk)

    def expect(self, expected):
        """Consume an exact prefix, reporting the captured bytes on mismatch."""
        deadline = time.monotonic() + self.timeout
        while len(self.pending) < len(expected):
            self.receive(deadline, expected)
        if not self.pending.startswith(expected):
            raise AssertionError(f"Expected {expected!r}, got {self.pending!r}")
        del self.pending[:len(expected)]

    def through(self, marker):
        """Consume firmware output through the first occurrence of a serial marker."""
        deadline = time.monotonic() + self.timeout
        while (end := self.pending.find(marker)) < 0:
            self.receive(deadline, marker)
        del self.pending[:end + len(marker)]

    def line(self):
        """Read one complete line while retaining any following output."""
        deadline = time.monotonic() + self.timeout
        while (end := self.pending.find(b"\r\n")) < 0:
            self.receive(deadline, b"\r\n")
        line = bytes(self.pending[:end])
        del self.pending[:end + 2]
        return line

    def send(self, data):
        """Inject bytes and flush the emulator's serial input pipe."""
        self.process.stdin.write(data)
        self.process.stdin.flush()

    def command(self, command, response):
        """Run a command and match its echo, response, and following prompt."""
        self.send(command + b"\r")
        self.expect(command + b"\r\n" + response + PROMPT)


def check_runtime_memory(build):
    """Rename the freestanding functions so the host C library stays untouched."""
    compiler = shlex.split(os.environ.get("HOST_CXX", "c++"))
    executable = Path(build) / "memory-test"
    subprocess.run([
        *compiler, "-std=c++20", "-Wall", "-Wextra", "-Werror", "-O2",
        "-Dmemcpy=MiniCopy", "-Dmemset=MiniFill", str(MINIOS / "kernel/runtime.cc"),
        str(Path(__file__).with_name("runtime-memory.cc")), "-o", str(executable),
    ], check=True)
    subprocess.run([executable], check=True)
    print("Freestanding memory alignment, tails and guard bytes: PASS", flush=True)


def check_object_pool(build):
    """Verify frame exhaustion and reuse independently of the CPU-specific allocator."""
    compiler = shlex.split(os.environ.get("HOST_CXX", "c++"))
    executable = Path(build) / "object-pool-test"
    subprocess.run([
        *compiler, "-std=c++20", "-Wall", "-Wextra", "-Werror", "-O2", "-I", str(MINIOS),
        str(Path(__file__).with_name("object-pool.cc")), "-o", str(executable),
    ], check=True)
    subprocess.run([executable], check=True)
    print("Kernel object alignment, exhaustion, reuse and frame reclamation: PASS", flush=True)


def check_driver_bus(build):
    """Exercise the same allocation-free registry linked into all eight kernels."""
    compiler = shlex.split(os.environ.get("HOST_CXX", "c++"))
    executable = Path(build) / "driver-bus-test"
    subprocess.run([
        *compiler, "-std=c++20", "-Wall", "-Wextra", "-Werror", "-I", str(MINIOS),
        str(Path(__file__).with_name("driver-bus.cc")), str(MINIOS / "drivers/device.cc"),
        str(MINIOS / "drivers/driver-bus.cc"), "-o", str(executable),
    ], check=True)
    subprocess.run([executable], check=True)
    print("Driver matching, IRQ routing and managed cleanup: PASS", flush=True)
    executable = Path(build) / "linux-platform-test"
    subprocess.run([
        *compiler, "-std=c++20", "-Wall", "-Wextra", "-Werror", "-I", str(MINIOS),
        str(Path(__file__).with_name("linux-platform.cc")), str(MINIOS / "drivers/device.cc"),
        str(MINIOS / "drivers/driver-bus.cc"), str(MINIOS / "compat/linux/platform.cc"),
        str(MINIOS / "compat/linux/io.cc"), str(MINIOS / "drivers/dma.cc"),
        str(MINIOS / "kernel/frame-allocator.cc"), str(MINIOS / "kernel/page-pool.cc"),
        "-o", str(executable),
    ], check=True)
    subprocess.run([executable], check=True)
    print("C driver API, coherent DMA, deferred probe, interrupts and rollback: PASS", flush=True)


def check_console(console, arch, build):
    """Check boot, repeated IRQ wakes, line handling, storage bounds and page reuse."""
    console.expect(f"MiniOS {arch}\r\n".encode() + PROMPT)
    console.command(b"info", f"arch {arch}\r\n".encode())
    serial = b"platform 2 irq 4 uart16550"
    if arch.startswith("arm"):
        serial = b"platform 1 irq 12 pl011" if arch == "armv6" else b"platform 1 irq 33 pl011"
    console.send(b"devices\r")
    console.expect(b"devices\r\n" + serial + b"\r\n")
    if arch == "arm64" and os.environ.get("RNG", "default") == "default":
        device = console.line().split()
        if device[:3] != [b"virtio-mmio", b"4", b"irq"] or device[4:] != [b"virtio-rng"]:
            raise RuntimeError(f"Missing entropy device binding: {device!r}")
    console.through(PROMPT)
    check_rebind(console, arch)
    console.command(b"sleep 0", b"slept\r\n")
    console.command(b"sleep 60001", b"usage: sleep MILLISECONDS (0-60000)\r\n")
    for _ in range(2):
        started = time.monotonic()
        # Queue a second command while waiting for the timer to verify UART input survives.
        console.send(b"sleep 120\rinfo\r")
        console.expect(b"sleep 120\r\nslept\r\n" + PROMPT)
        if time.monotonic() - started < 0.09:
            raise RuntimeError("The kernel sleep completed before the timer interval")
        console.expect(f"info\r\narch {arch}\r\n".encode() + PROMPT)
    console.command(b"mem", b"free pages 16/16\r\n")
    console.command(b"write greetings hello world", b"ok\r\n")
    console.command(b"ls", b"greetings\r\n")
    console.command(b"cat greetings", b"hello world\r\n")
    console.command(b"mem", b"free pages 15/16\r\n")
    console.command(b"write greetings hi", b"ok\r\n")
    console.command(b"cat greetings", b"hi\r\n")
    console.command(b"write bad/name x", b"invalid name\r\n")
    console.command(b"rm greetings", b"ok\r\n")
    console.command(b"cat greetings", b"file not found\r\n")
    console.command(b"mem", b"free pages 16/16\r\n")

    console.send(b"echo ob\x7fk\r\n")
    console.expect(b"echo ob\b \bk\r\nok\r\n" + PROMPT)
    oversized = b"echo " + b"x" * 250
    console.send(oversized + b"discard this suffix\n")
    console.expect(oversized + b"\a\r\nline too long\r\n" + PROMPT)

    for index in range(16):
        console.command(f"write f{index} payload".encode(), b"ok\r\n")
    console.command(b"mem", b"free pages 0/16\r\n")
    console.command(b"write overflow x", b"filesystem full\r\n")
    console.command(b"write f0 replaced", b"ok\r\n")
    console.command(b"rm f1", b"ok\r\n")
    console.command(b"write recycled", b"ok\r\n")
    console.command(b"cat recycled", b"\r\n")
    console.command(b"cat f0", b"replaced\r\n")
    if arch == "arm64":
        for _ in range(2):
            console.send(b"posix\r")
            console.expect(b"posix\r\n")
            console.expect(b"pthread: shared memory, join and TLS OK\r\n")
            console.expect(b"spawn: isolated address spaces and waitpid OK\r\n")
            console.expect(b"posix: user fault pid ")
            if not console.line().isdigit():
                raise AssertionError("Expected the fault to identify the terminated process")
            console.expect(b"mmap: zero-fill, unmap and invalid user address checks OK\r\n")
            console.expect(b"socket: UDP loopback and nonblocking recvfrom OK\r\n")
            console.expect(b"fs: directory, sparse file, stat and open-unlink OK\r\n")
            console.expect(b"fs: cwd, directory descriptors and atomic rename OK\r\n")
            console.expect(b"socket: TCP loopback, refusal and half-close OK\r\n")
            console.expect(b"fd: offsets, pipes, spawn environment and exec rollback OK\r\n")
            console.expect(b"posix: status 0, timer preemptions ")
            preemptions = console.line()
            if not preemptions.isdigit() or int(preemptions) == 0:
                raise AssertionError("A CPU-bound userspace thread was never preempted")
            console.expect(PROMPT)
    if arch == "arm64":
        check_shell(console, build)
    else:
        console.command(b"romls", b"hello\r\n")
        console.command(b"run hello", f"hello from {arch} user mode\r\nuser: status 0\r\n".encode())
    console.send(b"halt\r")
    console.expect(b"halt\r\nhalted\r\n")


def check_shell(console, build):
    """Exercise distinct ELF files, inherited endpoints, redirection and exec replacement."""
    console.send(b"sh\r")
    console.expect(b"sh\r\nsh$ ")
    echo_image_size = (Path(build) / "arm64" / "user" / "echo.elf").stat().st_size
    if echo_image_size <= 4096:
        raise AssertionError("ELF-stream fixture must exceed one pipe buffer")

    def command(line, output=b""):
        console.send(line + b"\r")
        console.expect(line + b"\r\n" + output + b"sh$ ")

    command(b"echo hello | wc -c", b"6\r\n")
    command(b"echo hello | cat | wc -c", b"6\r\n")
    command(b"echo hello | cat | cat | wc -c", b"6\r\n")
    command(b"cat /bin/echo | wc -c", f"{echo_image_size}\r\n".encode())
    command(b"echo 'hello | world' > /shell-file")
    command(b"echo after >> /shell-file")
    command(b"cat < /shell-file | wc -c", b"20\r\n")
    command(b"ls /", b"bin\r\netc\r\nshell-file\r\n")
    command(b"ls /bin | wc -c", b"128\r\n")
    command(b"ls /etc", b"resolv.conf\r\nnetwork\r\n")
    command(b"cat /etc/network", b"unconfigured\r\n")
    command(b"echo blocked > /etc/resolv.conf", b"sh: echo (errno 30)\r\n")
    command(b"env", b"PATH=/bin\r\nHOME=/\r\n")
    command(b"echo blocked > /bin/new", b"sh: echo (errno 30)\r\n")
    # Send control keys to the terminal, not directly to the program's process ID.
    console.send(b"cat | cat\r")
    console.expect(b"cat | cat\r\n")
    console.send(b"foreground\n")
    console.expect(b"foreground\r\n")
    console.send(b"\x1a")
    console.expect(b"[1] Stopped  cat | cat\r\nsh$ ")
    command(b"jobs", b"[1] Stopped  cat | cat\r\n")
    command(b"bg %1", b"[1] Running  cat | cat\r\n")
    console.send(b"fg %1\r")
    console.expect(b"fg %1\r\n")
    console.send(b"resumed\n")
    console.expect(b"resumed\r\n")
    console.send(b"\x03")
    console.expect(b"sh$ ")
    command(b"jobs")

    # A trailing ampersand starts a job while leaving the shell in the foreground.
    console.send(b"cat &\r")
    console.expect(b"cat &\r\n[1] ")
    if not console.line().isdigit():
        raise AssertionError("Expected a process group for the background job")
    console.expect(b"sh$ ")
    console.send(b"fg\r")
    console.expect(b"fg\r\n")
    console.send(b"from-background\n")
    console.expect(b"from-background\r\n")
    console.send(b"\x03")
    console.expect(b"sh$ ")

    console.send(b"echo discarded")
    console.expect(b"echo discarded")
    console.send(b"\x03")
    console.expect(b"\r\nsh$ ")
    command(b"echo shell-alive", b"shell-alive\r\n")

    # Waiting on completed background work must retain its result until the shell collects it.
    console.send(b"echo async > /job-result &\r")
    console.expect(b"echo async > /job-result &\r\n[1] ")
    if not console.line().isdigit():
        raise AssertionError("Expected a group ID for the background writer")
    console.expect(b"sh$ ")
    command(b"wait %1")
    command(b"cat /job-result", b"async\r\n")
    command(b"jobs")
    command(b"exec /missing", b"sh: /missing (errno 2)\r\n")
    command(b"mkdir workspace")
    command(b"cd workspace")
    command(b"pwd", b"/workspace\r\n")
    command(b"echo relative > greeting")
    command(b"cat < greeting", b"relative\r\n")
    command(b"mv /workspace /renamed")
    command(b"pwd", b"/renamed\r\n")
    command(b"mkdir nested")
    command(b"mv greeting nested")
    command(b"cd nested")
    command(b"cat ../nested/greeting", b"relative\r\n")
    command(b"cd")
    command(b"pwd", b"/\r\n")
    command(b"cd /bin")
    command(b"./echo relative-elf", b"relative-elf\r\n")
    command(b"cd /renamed/nested")
    console.send(b"exec pwd\r")
    console.expect(b"exec pwd\r\n/renamed/nested\r\nposix: status 0, timer preemptions ")
    if not console.line().isdigit():
        raise AssertionError("Expected the exec replacement's successful process exit")
    console.expect(PROMPT)


def boot(settings, run_target, timeout, check, extra_options=()):
    """Run a guest check against one QEMU invocation and always clean it up."""
    launch = [*shlex.split(make(*settings, run_target, capture=True)), *extra_options]
    with tempfile.TemporaryFile() as diagnostics:
        process = subprocess.Popen(
            launch, cwd=MINIOS, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=diagnostics
        )
        try:
            check(Console(process, timeout))
        except (AssertionError, OSError) as error:
            diagnostics.seek(0)
            output = diagnostics.read().decode(errors="replace").strip()
            raise RuntimeError(f"{error}\n{output}".rstrip()) from error
        finally:
            process.terminate()
            try:
                process.communicate(timeout=2)
            except subprocess.TimeoutExpired:
                process.kill()
                process.communicate()


def check_terminal(console, command):
    """Run the interactive terminal acceptance against either userspace ABI."""
    console.send(command + b"\r")
    console.expect(command + b"\r\ntty: partial line\r\n")
    console.send(b"abx\x7fc")
    console.expect(b"abx\b \bc" + b"tty: line terminator\r\n")
    console.send(b"\r")
    console.expect(b"\r\ntty: canonical EOF\r\n")
    console.send(b"\x04")
    console.expect(b"tty: signal waiting\r\n")
    console.send(b"\x03")
    console.expect(b"tty: interbyte waiting\r\n")
    console.send(b"mn")
    console.expect(b"tty: foreground job waiting\r\n")
    console.send(b"k")
    console.expect(b"tty: resumed writer\r\ntty: modes, signals and foreground job control OK\r\n"
                   b"posix: status 0, timer preemptions ")
    if not console.line().isdigit():
        raise AssertionError("Expected the terminal program to exit successfully")
    console.expect(PROMPT)


def check_device_binding(settings, timeout, build):
    """Keep rejected and unsupported slots visible without stealing an active instance."""
    volume = Path(build) / "readonly.raw"
    volume.write_bytes(bytes(256 * 1024))
    devices = (
        "-device", "virtio-balloon-device",
        "-object", "rng-builtin,id=rng0", "-device", "virtio-rng-device,rng=rng0",
        "-object", "rng-builtin,id=rng1", "-device", "virtio-rng-device,rng=rng1",
        "-drive", f"if=none,id=volume,format=raw,readonly=on,file={volume}",
        "-device", "virtio-blk-device,drive=volume",
    )

    def check(console):
        expect_arm64_boot(console, False)
        console.send(b"devices\r")
        console.expect(b"devices\r\nplatform 1 irq 33 pl011\r\n")
        slots = [console.line().split() for _ in range(4)]
        console.expect(PROMPT)
        if (any(len(row) != 5 or row[0] != b"virtio-mmio" or row[2] != b"irq" for row in slots)
                or len({row[3] for row in slots}) != 4
                or sorted((row[1], row[4]) for row in slots) != [
                    (b"2", b"unbound"), (b"4", b"unbound"),
                    (b"4", b"virtio-rng"), (b"5", b"unbound")]):
            raise AssertionError(f"Unexpected device ownership: {slots!r}")
        console.command(b"sleep 1", b"slept\r\n")

    boot((*settings, "RNG=", "SMP=1"), "run-command", timeout, check, devices)
    print("arm64 VirtIO duplicate, read-only and unknown devices: PASS", flush=True)


def check_external_image(settings, timeout, build):
    """Boot an independent C17 ELF and mapped asset without rebuilding the kernel."""
    directory = Path(build) / "arm64"
    kernel = directory / "minios.elf"
    before = hashlib.sha256(kernel.read_bytes()).digest()
    make(*settings, "user-sdk")
    compiler = shlex.split(os.environ.get("CLANGXX", "clang++"))
    linker = shlex.split(os.environ.get("LD_LLD", "ld.lld"))
    target = ["--target=aarch64-none-elf", "-mcpu=cortex-a53"]

    def compile_c(name, *defines):
        target_object = directory / (name + ".o")
        subprocess.run([
            *compiler, *target, "-x", "c", "-std=c17", "-O2", "-Wall", "-Wextra",
            "-Werror", "-ffreestanding", "-fno-stack-protector", "-fno-pic", "-fno-pie",
            "-I", str(MINIOS), *defines, "-c", str(Path(__file__).with_name(name + ".c")),
            "-o", str(target_object),
        ], check=True)
        return target_object

    def link_elf(name, *objects):
        program = directory / (name + ".elf")
        subprocess.run([
            *linker, "--gc-sections", "--strip-debug", "--build-id=none", "-z",
            "max-page-size=4096", "-T", str(MINIOS / "user" / "user.ld"),
            *map(str, objects), str(directory / "user" / "libminios-posix.a"),
            "-o", str(program),
        ], check=True)
        return program

    library = directory / "arithmetic.so"
    subprocess.run([
        *linker, "-shared", "--hash-style=sysv", "--build-id=none", "-z", "max-page-size=4096",
        str(compile_c("shared-object", "-fPIC")), "-o", str(library),
    ], check=True)
    kqueues = link_elf("kq-test", compile_c("kqueue"))
    loader = link_elf("dl-test", compile_c("dynamic-loader"))
    program = link_elf("external", compile_c("external"))
    fd_capacity = link_elf("fd-capacity", compile_c("descriptor-capacity"), compile_c("io-ring"))
    events = link_elf("events", compile_c("events", "-DMINIOS_NATIVE_POSIX"))
    bench = link_elf("kernel-bench", compile_c("kernel-bench", "-DMINIOS_NATIVE_POSIX"))
    simd = directory / "fpsimd-test.o"
    subprocess.run([
        *compiler, *target, "-c", str(Path(__file__).with_name("fpsimd-test.S")), "-o", str(simd),
    ], check=True)
    runtime = link_elf("runtime", compile_c("runtime"),
                       compile_c("signal-check", "-DMINIOS_NATIVE_POSIX"), simd)
    terminal = link_elf("terminal", compile_c("terminal-check", "-DMINIOS_NATIVE_POSIX"))
    pty = link_elf("pty-check", compile_c("pty-check", "-DMINIOS_NATIVE_POSIX"))
    smp = link_elf("smp", compile_c("smp"))
    links = link_elf("symlink-check", compile_c("symlink-check", "-DMINIOS_NATIVE_POSIX"))
    filesystem = link_elf("fs-capacity", compile_c("fs-capacity"))
    posix_ready = link_elf("posix-ready", compile_c("posix-ready"))
    task_capacity = link_elf("task-capacity", compile_c("task-capacity", "-DMINIOS_NATIVE_POSIX"))
    schedule = link_elf("schedule", compile_c("schedule", "-DMINIOS_NATIVE_POSIX"))
    lifecycle = link_elf("lifecycle", compile_c("lifecycle"))
    fork_memory = link_elf("fork-memory", compile_c("fork-memory", "-DMINIOS_NATIVE_POSIX"))

    asset = directory / "external-data"
    asset.write_bytes(b"first-page".ljust(4096, b"\x00") + b"second-page\n")
    image = directory / "expanded.img"
    subprocess.run([
        sys.executable, str(MINIOS / "tools" / "pack-system.py"), str(image),
        "--base", str(directory / "system.img"),
        "--elf", "external", str(program), "--elf", "runtime", str(runtime),
        "--elf", "terminal", str(terminal), "--elf", "smp", str(smp),
        "--elf", "kernel-bench", str(bench), "--elf", "events", str(events),
        "--elf", "fd-capacity", str(fd_capacity), "--elf", "kq-test", str(kqueues),
        "--elf", "dl-test", str(loader), "--file", "arithmetic.so", str(library),
        "--elf", "pty-check", str(pty),
        "--elf", "symlink-check", str(links),
        "--elf", "fs-capacity", str(filesystem),
        "--elf", "posix-ready", str(posix_ready),
        "--elf", "task-capacity", str(task_capacity),
        "--elf", "schedule", str(schedule),
        "--elf", "lifecycle", str(lifecycle),
        "--elf", "fork-memory", str(fork_memory),
        "--file", "external-data", str(asset),
    ], check=True)

    def check_cores(console, cores):
        console.expect(b"MiniOS arm64\r\n" + PROMPT)
        console.command(b"cpus", f"online cpus {cores}\r\n".encode())
        console.send(b"sh\r")
        console.expect(b"sh\r\nsh$ ")
        command = f"exec smp {cores}".encode()
        console.send(command + b"\r")
        console.expect(command + b"\r\nsmp: concurrent pthreads on distinct CPUs OK\r\n"
                       b"smp: exec replaced a live multithreaded image\r\n"
                       b"posix: status 0, timer preemptions ")
        if not console.line().isdigit():
            raise AssertionError("Expected the SMP pthread probe to exit successfully")
        console.expect(PROMPT)

    def check_dispatched_cpus(console, cores):
        console.expect(b"MiniOS arm64\r\n" + PROMPT)
        console.command(b"cpus", f"online cpus {cores}\r\n".encode())
        console.send(b"sh\r")
        console.expect(b"sh\r\nsh$ ")
        command = f"exec smp scan {cores}".encode()
        console.send(command + b"\r")
        console.expect(command + b"\r\nsmp: user instructions ran on every configured CPU\r\n"
                       b"posix: status 0, timer preemptions ")
        if not console.line().isdigit():
            raise AssertionError("Expected the CPU coverage probe to exit successfully")
        console.expect(PROMPT)

    def check(console):
        console.expect(b"MiniOS arm64\r\n" + PROMPT)
        console.send(b"sh\r")
        console.expect(b"sh\r\nsh$ ")
        console.send(b"/bin/external-data\r")
        console.expect(b"/bin/external-data\r\nsh: /bin/external-data (errno 13)\r\nsh$ ")
        console.send(b"external\r")
        console.expect(b"external\r\nposix: user fault pid ")
        if not console.line().isdigit():
            raise AssertionError("Expected the mapped tail to fault in the child process")
        console.expect(b"external ELF: private mmap and SIGBUS OK\r\nsh$ ")
        console.send(b"runtime\r")
        console.expect(b"runtime\r\nruntime: FP/SIMD, timer waits, poll and nonblocking sockets OK\r\n"
                       b"runtime: signal masks, alternate stack, EINTR and SA_RESTART OK\r\n"
                       b"runtime: positioned I/O, file resize and entropy OK\r\nsh$ ")
        console.send(b"pty-check\r")
        console.expect(b"pty-check\r\n" + PTY_REPORT + b"sh$ ")
        console.send(b"posix-ready\r")
        console.expect(b"posix-ready\r\n" + POSIX_READY_REPORT + b"sh$ ")
        console.send(b"runtime console\r")
        console.expect(b"runtime console\r\npoll: waiting for UART\r\n")
        console.send(b"q")
        console.expect(b"poll: UART ready without consuming its byte\r\nsh$ ")
        console.send(b"exit\r")
        console.expect(b"exit\r\nposix: status 0, timer preemptions ")
        if not console.line().isdigit():
            raise AssertionError("Expected normal shell exit after the external program")
        console.expect(PROMPT)
        console.send(b"sh\r")
        console.expect(b"sh\r\nsh$ ")
        check_terminal(console, b"exec terminal")

    boot((*settings, f"SYSTEM_IMAGE={image}"), "run-command", timeout, check)
    print("arm64 native POSIX mutexes, condition deadlines, semaphores, thread detach and spawn: PASS",
          flush=True)

    def check_stats(console, capacity=False, queries=False):
        console.send(b"stats\r")
        console.expect(b"stats\r\n")
        for kind in (b"kernel frames", b"descriptors"):
            console.expect(kind + b" live 0 peak ")
            peak, failed, errors = console.line().split()
            if failed != b"failed" or not errors.isdigit():
                raise AssertionError("Missing resource counters")
            if capacity and kind == b"descriptors" and (int(peak) < 1024 or not int(errors)):
                raise AssertionError("Descriptor pressure was not accounted")
        console.expect(b"workers online ")
        workers = console.line().split()
        if queries and (int(workers[0]) != 1 or not int(workers[2]) or not int(workers[-1])):
            raise AssertionError("Local worker execution counters did not advance")
        console.expect(PROMPT)

    def check_events(console, pressure):
        expect_arm64_boot(console, False)
        console.send(b"sh\r")
        console.expect(b"sh\r\nsh$ ")
        console.send(b"events\r")
        console.expect(b"events\r\nevents OK\r\nsh$ ")

        console.send(b"kq-test\r")
        console.expect(b"kq-test\r\ninput ready\r\n")
        console.send(b"z\r")
        console.expect(b"kqueue OK\r\nsh$ ")
        console.send(b"dl-test\r")
        console.expect(b"dl-test\r\nshared object OK\r\nsh$ ")
        command = b"fd-capacity pressure" if pressure else b"fd-capacity"
        console.send(command + b"\r")
        console.expect(command + b"\r\nfd-capacity OK\r\nsh$ ")
        console.send(b"exit\r")
        console.expect(b"exit\r\nposix: status 0, timer preemptions ")
        console.line()
        console.expect(PROMPT)
        check_stats(console, capacity=True)

    for cores, memory in ((1, "8M"), (2, "16M")):
        boot((*settings, f"SYSTEM_IMAGE={image}", f"SMP={cores}", f"MEMORY={memory}"),
             "run-command", timeout, lambda console: check_events(console, memory == "8M"))
    print("arm64 local shared object loading, relocations, symbol resolution and unload: PASS", flush=True)
    print("arm64 kqueue filters, descriptor sources, select, epoll and ring integration: PASS", flush=True)
    print("arm64 epoll, timerfd, eventfd, io_uring, splice, tee and IPv6 UDP loopback: PASS", flush=True)
    print("arm64 FSIZE, AS, file page sharing, pipe sizing, 64 listeners and 16 PTYs: PASS", flush=True)
    print("arm64 4097 descriptors, sparse fd 1048575, adjustable NOFILE, sparse 32 MiB mapping, shared semaphores, UDP and resource recovery: PASS",
          flush=True)

    def check_kernel_bench(console):
        """Validate the workloads, not a timing threshold tied to this host."""
        expect_arm64_boot(console, False)
        console.send(b"sh\r")
        console.expect(b"sh\r\nsh$ ")
        console.send(b"exec kernel-bench\r")
        console.expect(b"exec kernel-bench\r\n")
        for label in (b"malloc-free-64", b"map-touch-unmap", b"pipe-writev-readv", b"eventfd-epoll", b"thread-pipe-roundtrip"):
            console.expect(label + b" ")
            result = console.line()
            if not result.isdigit() or not int(result):
                raise AssertionError(f"Invalid benchmark result: {result!r}")
            print(f"arm64 QEMU SMP=1 {label.decode()}: {int(result)} ns/op", flush=True)
        console.expect(b"posix: status 0, timer preemptions ")
        if not console.line().isdigit():
            raise AssertionError("Kernel benchmark did not exit normally")
        console.expect(PROMPT)

    boot((*settings, f"SYSTEM_IMAGE={image}", "SMP=1", "MEMORY=16M"),
         "run-command", timeout, check_kernel_bench)

    def check_timers(console):
        """Exercise overlapping deadlines and cancellation with deterministic CPU ownership."""
        console.expect(b"MiniOS arm64\r\n" + PROMPT)
        console.send(b"sh\r")
        console.expect(b"sh\r\nsh$ ")
        console.send(b"exec runtime timers\r")
        console.expect(b"exec runtime timers\r\n"
                       b"runtime: timed wakeups, signal cancellation and slot reuse OK\r\n"
                       b"posix: status 0, timer preemptions ")
        if not console.line().isdigit():
            raise AssertionError("Expected the timer queue probe to exit successfully")
        console.expect(PROMPT)

    boot((*settings, f"SYSTEM_IMAGE={image}", "SMP=1"), "run-command", timeout, check_timers)
    print("arm64 wait deadlines and timer cancellation: PASS", flush=True)

    def check_pipe_waits(console):
        """Run blocked-reader and blocked-writer tests with deterministic CPU ownership."""
        console.expect(b"MiniOS arm64\r\n" + PROMPT)
        console.send(b"sh\r")
        console.expect(b"sh\r\nsh$ ")
        console.send(b"runtime pipe-waits\r")
        console.expect(b"runtime pipe-waits\r\n"
                       b"runtime: direct pipe waits, descriptor changes and hangup OK\r\nsh$ ")

    boot((*settings, f"SYSTEM_IMAGE={image}", "SMP=1"), "run-command", timeout, check_pipe_waits)
    print("arm64 direct pipe waits, descriptor replacement, EOF and EPIPE: PASS", flush=True)
    boot((*settings, f"SYSTEM_IMAGE={image}", "SMP=1"), "run-command", timeout,
         lambda console: check_priority(console, b"schedule"), SCHEDULE_CLOCK)
    print("arm64 native POSIX priority scheduling and fair wakeup: PASS", flush=True)
    boot((*settings, f"SYSTEM_IMAGE={image}", "MEMORY=16M", "SMP=2"), "run-command", timeout,
         lambda console: check_fork_memory(console, b"fork-memory"))
    print("arm64 native fork: four 4 MiB snapshots in 16 MiB RAM: PASS", flush=True)

    def check_lifecycle(console):
        """Verify separate joins, their signal restart, and orphaning across process-slot reuse."""
        console.expect(b"MiniOS arm64\r\n" + PROMPT)
        console.send(b"sh\r")
        console.expect(b"sh\r\nsh$ ")
        console.send(b"lifecycle\r")
        console.expect(b"lifecycle\r\n"
                       b"lifecycle: targeted joins, signal restart and child adoption OK\r\nsh$ ")

    boot((*settings, f"SYSTEM_IMAGE={image}", "SMP=1"), "run-command", timeout, check_lifecycle)
    print("arm64 join wakeups, signal restart and child adoption: PASS", flush=True)
    for memory, cores, command in (
        ("8M", 1, b"task-capacity exhaust"),
        ("16M", 2, b"task-capacity 32 96"),
        ("128M", 4, b"task-capacity 512 512"),
    ):
        boot((*settings, f"SYSTEM_IMAGE={image}", f"MEMORY={memory}", f"SMP={cores}"),
             "run-command", timeout, lambda console: check_task_capacity(console, command))
    print("arm64 task scaling: 8 MiB exhaustion recovery, 32+96 and 512+512 live tasks: PASS",
          flush=True)
    links_disk = directory / "symlink-data.raw"
    links_disk.write_bytes(bytes(256 * 1024))
    links_boot = (*settings, "SMP=1", f"SYSTEM_IMAGE={image}", f"DISK={links_disk}")
    for command, report in (
        (b"symlink-check", b"symlink: lookup, dangling creation, mount, loops and metadata OK"),
        (b"symlink-check reload", b"symlink: recovered target and file data after restart"),
    ):
        def check_links(console):
            console.expect(b"MiniOS arm64\r\n" + PROMPT)
            console.send(b"sh\r")
            console.expect(b"sh\r\nsh$ ")
            console.send(command + b"\r")
            console.expect(command + b"\r\n" + report + b"\r\nsh$ ")
        boot(links_boot, "run-disk-command", timeout, check_links)
    print("arm64 symbolic links, pathname resolution and disk recovery: PASS", flush=True)

    if hashlib.sha256(kernel.read_bytes()).digest() != before:
        raise AssertionError("Installing an external program changed the kernel image")

    corrupted = directory / "corrupt.img"
    data = bytearray(image.read_bytes())
    data[-1] ^= 1
    corrupted.write_bytes(data)

    def reject(console):
        console.expect(b"MiniOS: invalid /bin system image\r\nMiniOS arm64\r\n" + PROMPT)
        console.command(b"info", b"arch arm64\r\n")
        console.command(b"sh", b"posix: executable not found\r\n")

    boot((*settings, f"SYSTEM_IMAGE={corrupted}"), "run-command", timeout, reject)
    for cores, gic in ((2, 2), (4, 3)):
        boot((*settings, f"SYSTEM_IMAGE={image}", f"SMP={cores}", f"GIC={gic}"),
             "run-command", timeout, lambda console: check_cores(console, cores))
    print("arm64 SMP: concurrent shared-memory pthreads on GICv2 and GICv3: PASS", flush=True)

    def check_local_queries(console):
        console.expect(b"MiniOS arm64\r\n" + PROMPT)
        console.send(b"sh\r")
        console.expect(b"sh\r\nsh$ ")
        console.send(b"exec smp queries\r")
        console.expect(b"exec smp queries\r\n"
                       b"smp: identity and clock syscalls return on their worker CPU\r\n"
                       b"posix: status 0, timer preemptions ")
        if not console.line().isdigit():
            raise AssertionError("Expected the local syscall probe to exit cleanly")
        console.expect(PROMPT)
        check_stats(console, queries=True)

    boot((*settings, f"SYSTEM_IMAGE={image}", "SMP=2", "GIC=3"), "run-command", timeout,
         check_local_queries)
    print("arm64 SMP: worker-local identity, resource limits and clock syscalls: PASS", flush=True)

    def check_many_workers(console, count):
        console.expect(b"MiniOS arm64\r\n" + PROMPT)
        console.send(b"sh\r")
        console.expect(b"sh\r\nsh$ ")
        command = f"exec smp many {count}".encode()
        console.send(command + b"\r")
        console.expect(command + b"\r\nsmp: concurrent limit exchanges OK\r\n"
                       b"posix: status 0, timer preemptions ")
        if not console.line().isdigit():
            raise AssertionError("Expected the multi-worker probe to exit successfully")
        console.expect(PROMPT)

    cores = 32
    boot((*settings, f"SYSTEM_IMAGE={image}", f"SMP={cores}", "GIC=3"),
         "run-command", max(timeout, 20), lambda console: check_many_workers(console, cores))
    print(f"arm64 SMP: {cores} threads observe eight process-wide limit updates: PASS", flush=True)

    # QEMU virt maps CPU redistributors above 4 GiB once it exhausts the low GICR region.
    cores = 129
    boot((*settings, f"SYSTEM_IMAGE={image}", f"SMP={cores}", "GIC=3"),
         "run-command", max(timeout, 10), lambda console: check_dispatched_cpus(console, cores))
    print(f"arm64 SMP: all {cores} discovered CPUs online and executing user code: PASS", flush=True)
    print("arm64 external ELF, native heap, vector I/O, memory, FP/SIMD, sockets, PTY and terminal job control: PASS", flush=True)
    return pty


def check_disk(settings, timeout, build):
    """Verify fsync across reboots and recovery after corrupting the newest payload."""
    disk = Path(build) / "smoke-data.raw"
    disk.write_bytes(bytes(256 * 1024))
    settings = (*settings, f"DISK={disk}")

    def run(line, reply):
        def check(console):
            console.expect(b"MiniOS arm64\r\n" + PROMPT)
            console.command(line, reply + b"\r\nposix: status 0, timer preemptions 0\r\n")
        boot(settings, "run-disk-command", timeout, check)

    run(b"disk-save", b"disk: saved snapshot-one")
    run(b"disk-update", b"disk: saved snapshot-two")
    run(b"disk-read", b"disk: loaded snapshot-two")

    # Revision two uses slot zero. Change one payload byte without changing the commit record.
    with disk.open("r+b") as volume:
        offset = 512 + 2400
        volume.seek(offset)
        original = volume.read(1)
        volume.seek(offset)
        volume.write(bytes([original[0] ^ 0xff]))
    run(b"disk-read", b"disk: loaded snapshot-one")
    make(*settings, "size-check")
    print("arm64 filesystem recovery and image budget: PASS", flush=True)


def check_power(settings, timeout, build):
    """The emulator exits on reset under -no-reboot. Verify the unflushed file on the next boot."""
    disk = Path(build) / "power.raw"
    disk.write_bytes(bytes(1024 * 1024))
    custom = (*settings, f"DISK={disk}", "SMP=2")

    def transition(console, restart):
        console.expect(b"MiniOS arm64\r\n" + PROMPT)
        console.send(b"sh\r")
        console.expect(b"sh\r\nsh$ ")
        if restart:
            console.send(b"cat /shutdown-test\r")
            console.expect(b"cat /shutdown-test\r\nsaved\r\nsh$ ")
        else:
            console.send(b"echo saved > /shutdown-test\r")
            console.expect(b"echo saved > /shutdown-test\r\nsh$ ")
        console.send(b"exit\r")
        console.expect(b"exit\r\nposix: status 0, timer preemptions ")
        console.line()
        console.expect(PROMPT)
        command, reply = (b"reboot", b"restarting") if restart else (b"poweroff", b"powering off")
        console.send(command + b"\r")
        console.expect(command + b"\r\n" + reply + b"\r\n")
        if console.process.wait(timeout=timeout) != 0:
            raise AssertionError("Firmware did not complete the power transition")

    for restart in (False, True):
        boot(custom, "run-disk-command", timeout, lambda console: transition(console, restart))
    print("arm64 PSCI poweroff, filesystem sync and reset: PASS", flush=True)


def check_large_disk(settings, timeout, build):
    """Upgrade an original volume, reboot, and recover from a corrupted new generation."""
    folder = Path(build)
    legacy = (folder / "smoke-data.raw").read_bytes()
    disk = folder / "smoke-large-data.raw"
    disk.write_bytes(legacy)
    with disk.open("r+b") as volume:
        volume.truncate(1024 * 1024)
    settings = (*settings, f"DISK={disk}", f"SYSTEM_IMAGE={folder / 'arm64' / 'expanded.img'}")

    def run(line, reply):
        def check(console):
            console.expect(b"MiniOS arm64\r\n" + PROMPT)
            if line.startswith(b"fs-capacity "):
                console.send(b"sh\r")
                console.expect(b"sh\r\nsh$ ")
                console.send(line + b"\r")
                console.expect(line + b"\r\n")
                output = console.line()
                if output != reply:
                    raise AssertionError(f"Expected {reply!r}, got {output!r}")
                console.expect(b"sh$ ")
            else:
                console.command(line, reply + b"\r\nposix: status 0, timer preemptions 0\r\n")
        boot(settings, "run-disk-command", timeout, check)

    def latest_data_byte():
        with disk.open("rb") as volume:
            generations = []
            # The new format reserves the original 290 sectors and uses 519 per slot.
            for sector in (290, 809):
                volume.seek(sector * 512)
                magic, revision = struct.unpack("<8sQ", volume.read(16))
                if magic == b"MINIOFS2":
                    generations.append((revision, (sector + 7) * 512))
            if not generations:
                raise AssertionError("No version-two commit on the upgraded volume")
            return max(generations)[1]

    def flip_byte(offset):
        with disk.open("r+b") as volume:
            volume.seek(offset)
            original = volume.read(1)
            volume.seek(offset)
            volume.write(bytes([original[0] ^ 0xff]))

    run(b"disk-read", b"disk: loaded snapshot-one")
    run(b"fs-capacity populate", b"fs-capacity: 128 KiB file, 48 entries and space checks passed")
    run(b"fs-capacity one", b"fs-capacity: recovered generation one")
    first = latest_data_byte()
    flip_byte(first)
    run(b"disk-read", b"disk: loaded snapshot-one")
    flip_byte(first)
    run(b"fs-capacity update", b"fs-capacity: committed generation two")
    run(b"fs-capacity two", b"fs-capacity: recovered generation two")
    flip_byte(latest_data_byte())
    run(b"fs-capacity one", b"fs-capacity: recovered generation one")
    if disk.read_bytes()[:290 * 512] != legacy[:290 * 512]:
        raise AssertionError("Version-two commits changed the original snapshot sectors")
    make(*settings, "size-check")
    print("arm64 filesystem capacity, version-one migration and version-two recovery: PASS",
          flush=True)


def check_dhcp_timers(build):
    """Check short leases and rejection paths without wall-clock or a real DHCP server."""
    compiler = shlex.split(os.environ.get("HOST_CXX", "c++"))
    executable = Path(build) / "dhcp-state-test"
    case = Path(__file__).resolve().with_name("dhcp.cc")
    subprocess.run([
        *compiler, "-std=c++20", "-Wall", "-Wextra", "-Werror", "-I", str(MINIOS),
        str(case), str(MINIOS / "net/dhcp.cc"), str(MINIOS / "net/ipv4-config.cc"),
        "-o", str(executable),
    ], check=True)
    subprocess.run([executable], check=True)
    print("arm64 DHCP offer validation, renewal, rebinding and expiration: PASS", flush=True)


def check_tcp_stream(build):
    """Exercise packet ordering, send windows and loss recovery with a deterministic link."""
    compiler = shlex.split(os.environ.get("HOST_CXX", "c++"))
    executable = Path(build) / "tcp-state-test"
    case = Path(__file__).resolve().with_name("tcp.cc")
    subprocess.run([
        *compiler, "-std=c++20", "-Wall", "-Wextra", "-Werror", "-I", str(MINIOS),
        str(case), str(MINIOS / "net/tcp.cc"), str(MINIOS / "net/tcp-segment.cc"),
        str(MINIOS / "net/ipv4-config.cc"), "-o", str(executable),
    ], check=True)
    subprocess.run([executable], check=True)
    print("arm64 TCP reassembly, sliding windows, NewReno and retransmission timers: PASS",
          flush=True)


def wait_ipv4(console, address, mask, router, nameserver):
    """Wait for the address, route and DNS files to reflect a complete DHCP lease."""
    console.send(b"sh\r")
    console.expect(b"sh\r\nsh$ ")
    deadline = time.monotonic() + console.timeout
    while time.monotonic() < deadline:
        console.send(b"cat /etc/network\r")
        console.expect(b"cat /etc/network\r\n")
        first = console.line()
        if first == b"unconfigured":
            console.expect(b"sh$ ")
            time.sleep(0.025)
            continue
        if first != f"address {address}".encode():
            raise AssertionError(f"DHCP produced {first!r}, expected {address}")
        console.expect(f"netmask {mask}\r\nrouter {router}\r\nsh$ ".encode())
        console.send(b"cat /etc/resolv.conf\r")
        console.expect(f"cat /etc/resolv.conf\r\nnameserver {nameserver}\r\nsh$ ".encode())
        console.send(b"exit\r")
        console.expect(b"exit\r\nposix: status 0, timer preemptions ")
        if not console.line().isdigit():
            raise AssertionError("Expected a final preemption count")
        console.expect(PROMPT)
        return
    raise AssertionError("Timed out waiting for the DHCP configuration")


def expect_arm64_boot(console, uefi):
    """Wait for the MiniOS prompt, discarding only the firmware's serial output."""
    banner = b"MiniOS arm64\r\n"
    if uefi:
        console.through(b"MiniOS EFI: entering kernel\r\n")
        banner += b"boot: UEFI\r\n"
    console.expect(banner + PROMPT)


def check_task_capacity(console, arguments, uefi=False):
    """Run the memory pressure or simultaneous process and thread workload."""
    expect_arm64_boot(console, uefi)
    console.send(b"sh\r")
    console.expect(b"sh\r\nsh$ ")
    command = b"exec " + arguments
    console.send(command + b"\r")
    console.expect(command + b"\r\n" + TASK_CAPACITY_REPORT +
                   b"posix: status 0, timer preemptions ")
    if not console.line().isdigit():
        raise AssertionError("The task-capacity probe did not exit cleanly")
    console.expect(PROMPT)


def check_dhcp_dns(settings, timeout, uefi):
    """Negotiate a nondefault subnet and resolve a compressed alias over the VirtIO NIC."""
    network = (
        "NETWORK_CIDR=172.23.50.0/25", "NETWORK_GATEWAY=172.23.50.1",
        "NETWORK_DNS=172.23.50.2", "NETWORK_LEASE=172.23.50.21",
    )
    name = b"\x06minios\x04test\x00"
    question = name + struct.pack("!HH", 1, 1)

    with (socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as udp,
          socket.socket(socket.AF_INET, socket.SOCK_STREAM) as tcp):
        udp.bind(("127.0.0.1", 0))
        tcp.bind(("127.0.0.1", 0))
        forwards = (f"UDP_PORT={udp.getsockname()[1]}", f"TCP_PORT={tcp.getsockname()[1]}")

    with (socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as resolver,
          socket.socket(socket.AF_INET, socket.SOCK_STREAM) as stream_resolver):
        resolver.bind(("127.0.0.1", 0))
        resolver.settimeout(timeout)
        port = resolver.getsockname()[1]
        stream_resolver.bind(("127.0.0.1", port))
        stream_resolver.listen(1)
        stream_resolver.settimeout(timeout)

        def check(console):
            expect_arm64_boot(console, uefi)
            wait_ipv4(console, "172.23.50.21", "255.255.255.128", "172.23.50.1", "172.23.50.2")
            console.send(b"sh\r")
            console.expect(b"sh\r\nsh$ ")
            command = f"exec host MiNiOS.test. 172.23.50.1 {port}".encode()
            console.send(command + b"\r")
            console.expect(command + b"\r\n")
            query, peer = resolver.recvfrom(1024)
            if query[2:12] != struct.pack("!5H", 0x0100, 1, 0, 0, 0) or query[12:] != question:
                raise AssertionError(f"Unexpected DNS question {query!r}")

            def record(owner, kind, data):
                return owner + struct.pack("!HHIH", kind, 1, 60, len(data)) + data

            # CNAME RDATA references the second question label. The A owner points back
            # to the resulting compressed alias. The unrelated A answer must be ignored.
            reference = b"\xc0\x0c"
            alias = b"\x04edge\xc0\x13"
            alias_offset = 12 + len(question) + 12
            alias_reference = struct.pack("!H", 0xc000 | alias_offset)
            answers = record(reference, 5, alias)
            answers += record(b"\x09unrelated\xc0\x13", 1, bytes((192, 0, 2, 99)))
            answers += record(alias_reference, 1, bytes((192, 0, 2, 42)))
            response = struct.pack("!5H", 0x8180, 1, 3, 0, 0) + question + answers
            resolver.sendto(bytes((query[0] ^ 0xff, query[1])) + response, peer)
            resolver.sendto(query[:2] + response, peer)
            console.expect(b"192.0.2.42\r\nposix: status 0, timer preemptions 0\r\n" + PROMPT)

            console.send(b"sh\r")
            console.expect(b"sh\r\nsh$ ")
            console.send(command + b"\r")
            console.expect(command + b"\r\n")
            query, peer = resolver.recvfrom(1024)
            truncated = struct.pack("!5H", 0x8380, 1, 0, 0, 0) + question
            resolver.sendto(query[:2] + truncated, peer)

            def read_exact(connection, size):
                data = bytearray()
                while len(data) < size:
                    chunk = connection.recv(size - len(data))
                    if not chunk:
                        raise AssertionError("EOF inside a length-framed DNS message")
                    data.extend(chunk)
                return data

            connection, _ = stream_resolver.accept()
            with connection:
                connection.settimeout(timeout)
                (size,) = struct.unpack("!H", read_exact(connection, 2))
                if read_exact(connection, size) != query:
                    raise AssertionError("TCP resolver received a different DNS question")
                connection.sendall(struct.pack("!H", len(response) + 2) + query[:2] + response)
            console.expect(b"192.0.2.42\r\nposix: status 0, timer preemptions 0\r\n" + PROMPT)


        launch = "run-uefi-system-command" if uefi else "run-net-command"
        boot((*settings, *network, *forwards), launch, max(timeout, 15) if uefi else timeout, check)
    print("arm64 DHCP nondefault subnet, resolver files, DNS CNAME and TCP fallback: PASS", flush=True)


def check_network(settings, timeout, uefi):
    """Verify UDP, outbound TCP and inbound TCP using real VirtIO frames."""

    def reserve_port(kind):
        with socket.socket(socket.AF_INET, kind) as reservation:
            reservation.bind(("127.0.0.1", 0))
            return reservation.getsockname()[1]

    udp_port = reserve_port(socket.SOCK_DGRAM)
    tcp_port = reserve_port(socket.SOCK_STREAM)
    def read_to_eof(stream, limit):
        data = bytearray()
        while (part := stream.recv(4096)):
            data.extend(part)
            if len(data) > limit:
                raise AssertionError(f"Expected at most {limit} bytes, received {len(data)}")
        return data

    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as service:
        service.bind(("127.0.0.1", 0))
        service.listen(1)
        service.settimeout(timeout)
        outgoing_port = service.getsockname()[1]

        def check(console):
            expect_arm64_boot(console, uefi)

            wait_ipv4(console, "10.0.2.15", "255.255.255.0", "10.0.2.2", "10.0.2.3")

            # Open from the guest before transport input primes its ARP cache.
            command = f"tcp-connect {outgoing_port}".encode()
            console.send(command + b"\r")
            console.expect(command + b"\r\n")
            connection, _ = service.accept()
            with connection:
                connection.settimeout(timeout)
                request = read_to_eof(connection, 64)
                if request != b"MiniOS active open":
                    raise AssertionError(f"Unexpected active-open payload {request!r}")
                connection.sendall(b"host response")
                connection.shutdown(socket.SHUT_WR)
            console.expect(b"tcp active open finished\r\n"
                           b"posix: status 0, timer preemptions 0\r\n" + PROMPT)

            console.send(b"net\r")
            console.expect(b"net\r\nudp echo ready on 7000\r\n")
            packet = b"MiniOS VirtIO UDP\x00\xfe"
            with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as client:
                client.settimeout(timeout)
                client.sendto(packet, ("127.0.0.1", udp_port))
                received, _ = client.recvfrom(1500)
            if received != packet:
                raise AssertionError(f"Expected UDP payload {packet!r}, got {received!r}")
            console.expect(b"udp echo sent\r\nposix: status 0, timer preemptions 0\r\n" + PROMPT)

            # Rebind the same port immediately. Each payload exceeds both TCP receive windows.
            payload = bytes(range(256)) * 97
            for _ in range(2):
                console.send(b"tcp\r")
                console.expect(b"tcp\r\ntcp echo ready on 7002\r\n")
                with socket.create_connection(("127.0.0.1", tcp_port), timeout) as client:
                    client.sendall(payload)
                    client.shutdown(socket.SHUT_WR)
                    echo = read_to_eof(client, len(payload))
                if echo != payload:
                    raise AssertionError(f"TCP stream mismatch after receiving {len(echo)} bytes")
                console.expect(b"tcp echo finished\r\n"
                               b"posix: status 0, timer preemptions 0\r\n" + PROMPT)

            console.command(b"disk-read", b"disk: loaded snapshot-one\r\n"
                            b"posix: status 0, timer preemptions 0\r\n")

        launch = "run-uefi-system-command" if uefi else "run-system-command"
        boot((*settings, f"UDP_PORT={udp_port}", f"TCP_PORT={tcp_port}"),
             launch, max(timeout, 15) if uefi else timeout, check)
    mode = "UEFI " if uefi else ""
    print(f"arm64 {mode}VirtIO UDP and TCP active/passive stream tests: PASS", flush=True)


def check_priority(console, command):
    """Run single-CPU fixed-priority and ordinary wakeup probes against virtual time."""
    console.expect(b"MiniOS arm64\r\n" + PROMPT)
    console.send(b"sh\r")
    console.expect(b"sh\r\nsh$ ")
    console.send(command + b"\r")
    console.expect(command + b"\r\nschedule: creation attributes OK\r\n" +
                   SCHEDULE_REPORT + b"schedule: wake lag ns ")
    lag = int(console.line())
    console.expect(b"schedule: fair wakeup under ten CPU-bound peers OK\r\nsh$ ")
    print(f"arm64 {command.decode()}: fair wake lag {lag} ns under ten CPU-bound peers", flush=True)


def check_fork_memory(console, command):
    """Verify COW fault handling and kernel copy-out with live parent and child processes."""
    console.expect(b"MiniOS arm64\r\n" + PROMPT)
    console.send(b"sh\r")
    console.expect(b"sh\r\nsh$ ")
    command = b"exec " + command
    console.send(command + b"\r")
    console.expect(command + b"\r\n"
                   b"fork-memory: four snapshots, private writes and copy-out recovery OK\r\n"
                   b"posix: status 0, timer preemptions ")
    if not console.line().isdigit():
        raise AssertionError("Expected the fork probe to exit normally")
    console.expect(PROMPT)


def check_musl_image(settings, timeout, build, sysroot):
    """Link an unmodified static musl executable and run it on the same stock kernel."""
    directory = Path(build) / "arm64"
    compiler = shlex.split(os.environ.get("CLANG", os.environ.get("CLANGXX", "clang")))
    linker = shlex.split(os.environ.get("LD_LLD", "ld.lld"))
    library = sysroot / "lib"
    sources = ("musl-probe", "signal-check", "terminal-check", "symlink-check", "pty-check",
               "task-capacity", "schedule", "futex-queues", "fork-memory")
    objects = []
    elf = directory / "musl-probe.elf"
    legacy = directory / "musl-legacy.elf"
    terminal = directory / "musl-terminal.elf"
    links = directory / "musl-links.elf"
    pty = directory / "musl-pty.elf"
    scale = directory / "musl-capacity.elf"
    schedule = directory / "musl-schedule.elf"
    futex = directory / "futex-queues.elf"
    fork_memory = directory / "musl-fork-memory.elf"
    image = directory / "musl-system.img"
    for name in sources:
        source = Path(__file__).with_name(name + ".c")
        obj = directory / (name + "-musl.o")
        subprocess.run([
            *compiler, "--target=aarch64-linux-musl", "-mcpu=cortex-a53", f"--sysroot={sysroot}",
            "-x", "c", "-std=c17", "-D_POSIX_C_SOURCE=200809L", "-D_XOPEN_SOURCE=700",
            "-D_DEFAULT_SOURCE",
            "-O2", "-Wall", "-Wextra", "-Werror", "-fno-pic", "-fno-pie",
            "-c", str(source), "-o", str(obj),
        ], check=True)
        objects.append(str(obj))
    for target, layout, inputs in ((elf, [], objects[:2]),
                                   (legacy, ["--image-base=0xc0000000"], objects[:2]),
                                   (terminal, [], objects[2:3]), (links, [], objects[3:4]),
                                   (pty, [], objects[4:5]), (scale, [], objects[5:6]),
                                   (schedule, [], objects[6:7]), (futex, [], objects[7:8]),
                                   (fork_memory, [], objects[8:9])):
        subprocess.run([
            *linker, "-static", "--gc-sections", "--strip-debug", "--build-id=none", *layout,
            str(library / "crt1.o"), str(library / "crti.o"), *inputs, str(library / "libc.a"),
            str(library / "crtn.o"), "-o", str(target),
        ], check=True)
    subprocess.run([
        sys.executable, str(MINIOS / "tools" / "pack-system.py"), str(image),
        "--base", str(directory / "system.img"), "--linux-elf", "musl-probe", str(elf),
        "--linux-elf", "musl-legacy", str(legacy),
        "--linux-elf", "musl-terminal", str(terminal), "--linux-elf", "musl-links", str(links),
        "--linux-elf", "musl-pty", str(pty),
        "--linux-elf", "musl-capacity", str(scale),
        "--linux-elf", "musl-schedule", str(schedule),
        "--linux-elf", "futex-queues", str(futex),
        "--linux-elf", "musl-fork-memory", str(fork_memory),
    ], check=True)
    report = (
        b"musl: load address, AT_RANDOM and VirtIO entropy OK\r\n"
        b"musl: ELF startup, TLS, malloc, stdio, stat, poll and time OK\r\n"
        b"musl: pthread create/join, mutex, condition and thread-local errno OK\r\n"
        b"musl: child exec into native ELF\r\n"
        b"musl: readdir, fork, shared offsets, exec and waitpid OK\r\n"
        b"musl: posix_spawn redirect and exec error propagation OK\r\n"
        b"musl: positioned I/O, file resize and shared offset OK\r\n"
        b"musl: signal masks, alternate stack, EINTR and SA_RESTART OK\r\n"
    )

    def start_shell(console):
        console.expect(b"MiniOS arm64\r\n" + PROMPT)
        console.send(b"sh\r")
        console.expect(b"sh\r\nsh$ ")

    def check(console):
        start_shell(console)
        for command in (b"musl-probe argv-ok", b"musl-legacy legacy-ok"):
            console.send(command + b"\r")
            console.expect(command + b"\r\n" + report + b"sh$ ")
        console.send(b"musl-links\r")
        console.expect(b"musl-links\r\n"
                       b"symlink: lookup, dangling creation, mount, loops and metadata OK\r\nsh$ ")
        console.send(b"musl-pty\r")
        console.expect(b"musl-pty\r\n" + PTY_REPORT + b"sh$ ")
        console.send(b"exec musl-probe argv-ok\r")
        console.expect(b"exec musl-probe argv-ok\r\n" + report +
                       b"posix: status 0, timer preemptions ")
        if not console.line().isdigit():
            raise AssertionError("Expected the replacement executable to exit successfully")
        console.expect(PROMPT)
        console.send(b"sh\r")
        console.expect(b"sh\r\nsh$ ")
        check_terminal(console, b"exec musl-terminal")

    def check_without_entropy(console):
        start_shell(console)
        console.send(b"exec musl-probe no-entropy\r")
        console.expect(b"exec musl-probe no-entropy\r\n"
                       b"musl: no entropy device, no AT_RANDOM or fabricated bytes\r\n"
                       b"posix: status 0, timer preemptions ")
        if not console.line().isdigit():
            raise AssertionError("Expected the no-entropy executable to exit successfully")
        console.expect(PROMPT)

    custom = (*settings, f"SYSTEM_IMAGE={image}", f"DISK={Path(build) / 'smoke-data.raw'}")
    boot(custom, "run-command", timeout, check)

    def check_scheduling_and_futex(console):
        check_priority(console, b"musl-schedule")
        console.send(b"exec futex-queues\r")
        console.expect(b"exec futex-queues\r\n"
                       b"futex: private keys, bitsets, requeue and waiter cleanup OK\r\n"
                       b"posix: status 0, timer preemptions ")
        if not console.line().isdigit():
            raise AssertionError("Expected the futex wait queue probe to exit cleanly")
        console.expect(PROMPT)

    boot((*custom, "SMP=1"), "run-command", timeout, check_scheduling_and_futex, SCHEDULE_CLOCK)
    print("arm64 unmodified musl: POSIX priority scheduling and futex queues: PASS", flush=True)
    boot((*custom, "MEMORY=16M", "SMP=2"), "run-command", timeout,
         lambda console: check_fork_memory(console, b"musl-fork-memory"))
    print("arm64 unmodified musl fork: snapshots, copy-out and mprotect: PASS", flush=True)
    boot((*custom, "MEMORY=64M", "SMP=2"), "run-command", timeout,
         lambda console: check_task_capacity(console, b"musl-capacity threads 64"))
    print("arm64 unmodified musl: 64 simultaneous pthreads: PASS", flush=True)
    boot((*custom, "RNG="), "run-command", timeout, check_without_entropy)
    make(*custom, "size-check")
    print("arm64 unmodified musl: normal and legacy ELF, POSIX probes, PTY and terminal job control: PASS", flush=True)


def check_uefi(settings, timeout, build):
    """Scan the physical EFI disk, boot both GIC configurations and reject a changed kernel."""
    disk = Path(build) / "smoke-data.raw"
    settings = (*settings, f"DISK={disk}", "SMP=2")
    make(*settings, "uefi-image")

    def check_boot(console):
        expect_arm64_boot(console, uefi=True)
        console.send(b"sh\r")
        console.expect(b"sh\r\nsh$ ")
        console.send(b"echo efi | wc -c\r")
        console.expect(b"echo efi | wc -c\r\n4\r\nsh$ ")
        console.send(b"cat /data/version\r")
        console.expect(b"cat /data/version\r\nsnapshot-onesh$ ")
        console.send(b"exit\r")
        console.expect(b"exit\r\nposix: status 0, timer preemptions ")
        if not console.line().isdigit():
            raise AssertionError("UEFI shell did not finish normally")
        console.expect(PROMPT)

    for gic in (2, 3):
        boot((*settings, f"GIC={gic}"), "run-uefi-command", max(timeout, 15), check_boot)

    # Locate the FAT16 root entry and change one byte after the kernel envelope.
    # The file here belongs to the temporary test directory, never the caller's image.
    image = Path(build) / "arm64" / "minios-uefi.img"
    with image.open("r+b") as file:
        file.seek(2 * 512 + 32)
        partition = struct.unpack("<Q", file.read(8))[0] * 512
        file.seek(partition + 11)
        sector, cluster_sectors, reserved, copies, entries, _, _, fat = struct.unpack(
            "<HBHBHHBH", file.read(13)
        )
        root = partition + (reserved + copies * fat) * sector
        file.seek(root)
        records = file.read(entries * 32)
        first = next(index for index in range(0, len(records), 32)
                     if records[index:index + 11] == b"MINIOS  BIN")
        cluster = struct.unpack_from("<H", records, first + 26)[0]
        offset = root + entries * 32 + (cluster - 2) * cluster_sectors * sector
        file.seek(offset + 16)
        original = file.read(1)
        file.seek(offset + 16)
        file.write(bytes([original[0] ^ 0xff]))

    def check_rejected(console):
        console.through(b"MiniOS EFI: boot files missing, invalid or unreadable\r\n")
        if b"boot: UEFI" in console.pending:
            raise AssertionError("EFI started a kernel whose payload checksum is invalid")

    boot(settings, "run-uefi-command", max(timeout, 15), check_rejected)
    make(*settings, "uefi-size-check")
    print("arm64 UEFI: GICv2/v3, userland, persistent storage and CRC rejection: PASS", flush=True)


def check_foreground(settings, timeout, build, arch):
    """Validate user paging and fault recovery using external machine-specific ELF files."""
    directory = Path(build) / arch
    source = Path(__file__).with_name("foreground.cc")
    make(*settings, f"FOREGROUND_TEST_SOURCE={source}", "foreground-probes")
    asset = directory / "shared-data"
    asset.write_bytes(b"readonly system data\n")

    wrong = directory / "wrong-machine.elf"
    content = bytearray((directory / "user" / "hello.elf").read_bytes())
    content[18:20] = b"\0\0"
    wrong.write_bytes(content)
    image = directory / "foreground-system.img"
    items = ["--file", "shared-data", str(asset), "--elf", "wrong-machine", str(wrong)]
    probes = ("checks", "fault", "code", "guard", "spin")
    if arch not in ("mips", "mipsel"):
        probes += ("noexec",)
    for name in probes:
        items.extend(("--elf", name, str(directory / "user" / f"probe-{name.upper()}.elf")))
    subprocess.run([
        sys.executable, str(MINIOS / "tools" / "pack-system.py"), str(image),
        "--base", str(directory / "system.img"), *items,
    ], check=True)

    def check(console):
        console.expect(f"MiniOS {arch}\r\n".encode() + PROMPT)
        console.command(b"romcat shared-data", b"readonly system data\r\n")
        console.command(b"run shared-data", b"user: unsupported executable\r\n")
        console.command(b"run wrong-machine", b"user: invalid ELF\r\n")
        console.command(b"run checks", b"foreground: data, zero fill and syscall validation OK\r\n"
                                        b"user: status 0\r\n")
        console.command(b"mem", b"free pages 16/16\r\n")
        console.send(b"stats\r")
        console.expect(b"stats\r\nkernel frames live 0 peak 2 failed 0\r\ndescriptors live 0 peak ")
        # Reserving a slot for an open that later fails may temporarily raise the peak.
        peak, failed, errors = console.line().split()
        if int(peak) < 6 or failed != b"failed" or errors != b"0":
            raise AssertionError("Unexpected foreground descriptor accounting")
        console.expect(PROMPT)
        for name, status in ((b"fault", 139), (b"code", 139), (b"guard", 139), (b"spin", 124)):
            console.command(b"run " + name, f"user: status {status}\r\n".encode())
        if "noexec" in probes:
            console.command(b"run noexec", b"user: status 139\r\n")
        console.command(b"run checks", b"foreground: data, zero fill and syscall validation OK\r\n"
                                        b"user: status 0\r\n")
        console.command(b"sleep 15", b"slept\r\n")

    custom = (*settings, f"SYSTEM_IMAGE={image}")
    make(*custom, "all")
    boot(custom, "run-command", timeout, check)

    corrupt = directory / "foreground-corrupt.img"
    contents = bytearray(image.read_bytes())
    contents[-1] ^= 1
    corrupt.write_bytes(contents)
    custom = (*settings, f"SYSTEM_IMAGE={corrupt}")

    def reject(console):
        console.expect(f"MiniOS {arch}\r\nMiniOS: invalid /bin system image\r\n".encode() + PROMPT)
        console.command(b"run hello", b"user: executable not found\r\n")

    make(*custom, "all")
    boot(custom, "run-command", timeout, reject)
    print(f"{arch} native ELF, VFS, poll, sparse descriptors, protected memory, watchdog and image CRC: PASS", flush=True)


def smoke(arch, build, timeout, network, musl_sysroot, desktop, micropython_elf, uefi):
    """Build one target and exercise its available kernel and user interfaces."""
    settings = (f"ARCH={arch}", f"BUILD={build}")
    make(*settings, "all")
    boot((*settings, "SMP=1"), "run-command", timeout, lambda console: check_console(console, arch, build))
    if arch in ("x86", "x64"):
        check_hotplug(boot, settings, arch, timeout)
    if arch != "arm64":
        check_foreground(settings, timeout, build, arch)
    if arch == "arm64":
        check_device_binding(settings, timeout, build)
        pty_program = check_external_image(settings, timeout, build)
        check_disk(settings, timeout, build)
        check_power(settings, timeout, build)
        check_large_disk(settings, timeout, build)
        if uefi:
            check_uefi(settings, timeout, build)
        if musl_sysroot is not None:
            check_musl_image(settings, timeout, build, musl_sysroot)
        python_image = None
        if micropython_elf is not None:
            python_image = check_micropython(make, boot, settings, timeout, build, MINIOS,
                                            micropython_elf)
        if desktop:
            directory = Path(build) / "arm64"
            graphical_image = directory / "desktop-system.img"
            subprocess.run([
                sys.executable, str(MINIOS / "tools" / "pack-system.py"), str(graphical_image),
                "--base", str(python_image or directory / "system.img"),
                "--elf", "pty-check", str(pty_program),
            ], check=True)
            graphical = (*settings, f"SYSTEM_IMAGE={graphical_image}")
            check_desktop(make, boot, graphical, timeout, build, MINIOS, python=python_image is not None,
                          uefi=uefi, pty=True)
        if network:
            check_dhcp_timers(build)
            check_tcp_stream(build)
            network_settings = (*settings, f"DISK={Path(build) / 'smoke-data.raw'}")
            if uefi:
                make(*network_settings, "uefi-image")
            check_network(network_settings, timeout, uefi)
            check_dhcp_dns(network_settings, timeout, uefi)


def shutdown(signum, _frame):
    """Unwind active process and build cleanup on SIGTERM."""
    raise SystemExit(128 + signum)


def main():
    signal.signal(signal.SIGTERM, shutdown)
    arches = make("list-archs", capture=True).split()
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("arch", nargs="*", metavar="ARCH", help=", ".join(arches))
    parser.add_argument("--timeout", type=float, default=5, help="seconds for each serial response")
    parser.add_argument("--desktop", action="store_true", help="verify ARM64 desktop through QMP")
    parser.add_argument("--uefi", action="store_true", help="verify ARM64 EDK2 firmware boot")
    parser.add_argument("--network", action="store_true", help="verify ARM64 DHCP, DNS, UDP and TCP using localhost fixtures")
    parser.add_argument("--musl-sysroot", type=Path, help="run a static AArch64 musl libc program")
    parser.add_argument("--micropython-elf", type=Path, help="verify a static MicroPython Unix ELF")
    options = parser.parse_args()
    if options.timeout <= 0:
        parser.error("--timeout must be positive")
    for arch in options.arch:
        if arch not in arches:
            parser.error(f"unknown architecture {arch!r}")

    if options.desktop and options.arch and "arm64" not in options.arch:
        parser.error("--desktop requires the arm64 target")
    if options.uefi and options.arch and "arm64" not in options.arch:
        parser.error("--uefi requires the arm64 target")
    if options.network and options.arch and "arm64" not in options.arch:
        parser.error("--network requires the arm64 target")

    if options.musl_sysroot is not None:
        if options.arch and "arm64" not in options.arch:
            parser.error("--musl-sysroot requires the arm64 target")
        options.musl_sysroot = options.musl_sysroot.resolve()
        for name in ("lib/crt1.o", "lib/crti.o", "lib/crtn.o", "lib/libc.a", "include/stdio.h"):
            if not (options.musl_sysroot / name).is_file():
                parser.error(f"{options.musl_sysroot} is missing {name}")

    if options.micropython_elf is not None:
        if options.arch and "arm64" not in options.arch:
            parser.error("--micropython-elf requires the arm64 target")
        options.micropython_elf = options.micropython_elf.resolve()
        if not options.micropython_elf.is_file():
            parser.error(f"MicroPython ELF does not exist: {options.micropython_elf}")

    success = True
    with tempfile.TemporaryDirectory(prefix="minios-smoke-") as build:
        check_runtime_memory(build)
        check_object_pool(build)
        check_driver_bus(build)
        for arch in options.arch or arches:
            try:
                smoke(arch, build, options.timeout, options.network, options.musl_sysroot,
                      options.desktop, options.micropython_elf, options.uefi)
            except (OSError, RuntimeError, subprocess.CalledProcessError) as error:
                print(f"{arch}: FAIL\n{error}", flush=True)
                success = False
            else:
                print(f"{arch}: PASS", flush=True)
    return 0 if success else 1


if __name__ == "__main__":
    raise SystemExit(main())
