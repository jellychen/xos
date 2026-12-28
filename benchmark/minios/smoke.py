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
import zlib

from python_runtime import check_micropython
from ipv6_peer import check_ipv6
from desktop import check_desktop
from hotplug import check_hotplug, check_rebind


MINIOS = Path(__file__).resolve().parents[2] / "components" / "minios"
PROMPT = b"mini> "
KERNEL_WORKLOADS = ("malloc-free-64", "map-touch-unmap", "pipe-writev-readv",
                    "descriptor-sched-query", "eventfd-epoll",
                    "thread-pipe-roundtrip", "unix-stream", "unix-dgram", "unix-seqpacket",
                    "yield-8-threads", "guarded-stack", "ring-poll", "ring-poll-256",
                    "fork-sparse-bss", "map-4-processes", "yield-uneven", "semaphore-roundtrip",
                    "pread-8-threads", "thread-burst-20", "map-file-sparse", "process-burst-7",
                    "udp-burst-16", "madvise-cold-8", "semaphore-after-pageout",
                    "pageout-read-8", "fork-pageout-8", "sigmask-8-threads", "msync-shared-page",
                    "prlimit-child", "mq-priority-pair", "boottime-expire-read",
                    "msync-store", "pread-shared-byte", "msync-resident-16",
                    "unix-path-connect", "unix-pass-right", "ring-fixed-link",
                    "ring-notify", "splice-stream-page", "mq-flags-cycle", "mq-deadline-cycle",
                    "udp-message-pair", "tcp-message-pair", "tcp-waitall", "tcp-accept-flags",
                    "unix-flags-pair", "local-waitall",
                    "socket-timeouts", "mq-signal-pair", "pty-open-line", "pty-canonical",
                    "pty-window-flow", "lock-range-pair", "nice-set-query",
                    "mlock-pair", "descriptor-alias", "nice-group-query", "limit-read-write",
                    "system-identity",
                    "thread-detach", "condition-handoff",
                    "clock-expired", "fork-cow-writers", "cancel-cleanup", "policy-roundtrip",
                    "fork-exec-wait", "shared-page-fork", "truncate-refault", "truncate-fork",
                    "msync-lock-conflict", "signal-queue-wait", "signal-poll-empty",
                    "child-stop-continue", "action-query", "handler-alt-return", "suspend-restore",
                    "select-sparse-1024", "pselect-ready-mask", "ppoll-ready-mask",
                    "symlink-cycle")
PTY_REPORT = b"pty: allocation, isolation, termios, window signal and hangup OK\r\n"
POSIX_READY_REPORT = (b"posix-ready: descriptors, mutexes, condition variables, semaphores, "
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


def check_patterns(build):
    """Compare the freestanding matcher to exhaustive, bounded star partitions."""
    compiler = shlex.split(os.environ.get("HOST_CXX", "c++"))
    executable = Path(build) / "pattern-model"
    subprocess.run([
        *compiler, "-std=c++20", "-Wall", "-Wextra", "-Werror", "-O2", "-fno-builtin",
        "-Dfnmatch=MiniOSMatch", "-I", str(MINIOS), str(Path(__file__).with_name("pattern-model.cc")),
        str(MINIOS / "user/fnmatch.cc"), str(MINIOS / "user/ctype.cc"), "-o", str(executable),
    ], check=True)
    subprocess.run([executable], check=True)


def check_formats(build):
    """Keep the host reference symbols independent of the MiniOS byte formatter."""
    compiler = shlex.split(os.environ.get("HOST_CXX", "c++"))
    common = [*compiler, "-std=c++20", "-Wall", "-Wextra", "-Werror", "-O2", "-fno-builtin",
              "-I", str(MINIOS)]
    root = Path(build)
    functions = "printf vprintf fprintf dprintf sprintf vsprintf vsnprintf asprintf vasprintf".split()
    aliases = [f"-D{name}=MiniOS_{name}" for name in functions]
    subprocess.run([*common, *aliases, "-Dsnprintf=MiniOSBounded", "-c",
                    str(MINIOS / "user/format-output.cc"), "-o", root / "format-output.o"], check=True)
    executable = root / "format-model"
    subprocess.run([*common, str(Path(__file__).with_name("format-model.cc")),
                    str(MINIOS / "user/format.cc"), str(MINIOS / "user/format-float.cc"),
                    root / "format-output.o", "-o", executable], check=True)
    subprocess.run([executable], check=True)


def check_characters(build):
    """Compare the native codec to an independent enumeration of valid UTF-8."""
    compiler = shlex.split(os.environ.get("HOST_CXX", "c++"))
    names = ("setlocale localeconv newlocale duplocale freelocale uselocale getlocalename_l "
             "btowc wctob mbrlen mbsinit mbrtowc wcrtomb mbrtoc16 mbrtoc32 c16rtomb c32rtomb "
             "mbsrtowcs mbsnrtowcs wcsrtombs wcsnrtombs mbstowcs wcstombs mblen mbtowc wctomb")
    aliases = [f"-D{name}=MiniOS_{name}" for name in names.split()]
    executable = Path(build) / "character-model"
    subprocess.run([*compiler, "-std=c++20", "-Wall", "-Wextra", "-Werror", "-O2",
                    "-fno-builtin", "-I", str(MINIOS), "-DMINIOS_MODULE_utf8=1", *aliases,
                    str(Path(__file__).with_name("character-model.cc")),
                    str(MINIOS / "user/locale.cc"), str(MINIOS / "user/multibyte.cc"),
                    "-o", executable], check=True)
    subprocess.run([executable], check=True)


def check_thread_storage(build):
    """Run the resolver against tracked storage and simultaneous compiler descriptors."""
    compiler = shlex.split(os.environ.get("HOST_CXX", "c++"))
    executable = Path(build) / "thread-storage-model"
    backend = Path(build) / "thread-storage.o"
    common = [*compiler, "-std=c++20", "-Wall", "-Wextra", "-Werror", "-O2", "-I", str(MINIOS)]
    subprocess.run([*common, "-ffreestanding", "-fno-builtin",
                    "-D__emutls_get_address=MiniOSResolve", "-Dposix_memalign=MiniOSAligned",
                    "-Drealloc=MiniOSResize", "-Dfree=MiniOSRelease",
                    "-c", str(MINIOS / "user/thread-storage.cc"), "-o", backend], check=True)
    subprocess.run([*common, "-pthread", str(Path(__file__).with_name("thread-storage-model.cc")),
                    backend, "-o", executable], check=True)
    subprocess.run([executable], check=True)


def check_memory_streams(build):
    """Compare native memory streams with a byte and wide array model."""
    compiler = shlex.split(os.environ.get("HOST_CXX", "c++"))
    names = "fmemopen open_memstream open_wmemstream".split()
    aliases = [f"-D{name}=MiniOS_{name}" for name in names]
    executable = Path(build) / "stream-model"
    common = [*compiler, "-std=c++20", "-Wall", "-Wextra", "-Werror", "-O2",
              "-fno-builtin", "-I", str(MINIOS), "-DMINIOS_MODULE_memstream=1",
              "-DMINIOS_MODULE_wide_io=1", "-Drealloc=MiniOSStreamResize", *aliases]
    backend = Path(build) / "memstream.o"
    subprocess.run([*common, "-ffreestanding", "-c", str(MINIOS / "user/memstream.cc"),
                    "-o", backend], check=True)
    subprocess.run([*common, str(Path(__file__).with_name("stream-model.cc")),
                    backend, "-o", executable], check=True)
    subprocess.run([executable], check=True)


def check_input(build):
    """Compare target scan conversions with host strtof and strtod bit for bit."""
    compiler = shlex.split(os.environ.get("HOST_CXX", "c++"))
    names = "scanf vscanf fscanf vfscanf sscanf vsscanf".split()
    aliases = [f"-D{name}=MiniOS_{name}" for name in names]
    executable = Path(build) / "scan-model"
    subprocess.run([*compiler, "-std=c++20", "-Wall", "-Wextra", "-Werror", "-O2",
                    "-fno-builtin", "-I", str(MINIOS), *aliases,
                    str(Path(__file__).with_name("scan-model.cc")),
                    str(MINIOS / "user/scanf.cc"), str(MINIOS / "user/scan-float.cc"),
                    "-o", executable], check=True)
    subprocess.run([executable], check=True)


def check_scheduler_queues(build):
    """Check concurrent FIFO ownership, ready ordering and task slot rollback."""
    compiler = shlex.split(os.environ.get("HOST_CXX", "c++"))
    for name in ("ready-index", "idle-queue", "idle-layout", "task-table", "compressed-page"):
        executable = Path(build) / f"{name}-test"
        subprocess.run([
            *compiler, "-std=c++20", "-Wall", "-Wextra", "-Werror", "-O2", "-pthread",
            "-I", str(MINIOS), str(Path(__file__).with_name(f"{name}.cc")), "-o", str(executable),
        ], check=True)
        subprocess.run([executable], check=True, timeout=60)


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


def check_writeback(build):
    """Exercise the kernel snapshot writer with a fault-injecting block device."""
    compiler = shlex.split(os.environ.get("HOST_CXX", "c++"))
    executable = Path(build) / "writeback-test"
    subprocess.run([
        *compiler, "-std=c++20", "-Wall", "-Wextra", "-Werror", "-O2", "-I", str(MINIOS),
        str(Path(__file__).with_name("writeback.cc")), str(MINIOS / "fs/disk.cc"),
        "-o", str(executable),
    ], check=True)
    subprocess.run([executable], check=True)


def check_volume(build):
    """Check volume decoding, parent translation and failed attachment rollback."""
    compiler = shlex.split(os.environ.get("HOST_CXX", "c++"))
    executable = Path(build) / "volume-test"
    subprocess.run([
        *compiler, "-std=c++20", "-Wall", "-Wextra", "-Werror", "-O2", "-I", str(MINIOS),
        str(Path(__file__).with_name("volume.cc")), str(MINIOS / "fs/volume.cc"),
        "-o", str(executable),
    ], check=True)
    subprocess.run([executable], check=True)


def check_driver_bus(build):
    """Exercise the same allocation-free registry linked into all eight kernels."""
    compiler = shlex.split(os.environ.get("HOST_CXX", "c++"))
    executable = Path(build) / "net-queues-test"
    subprocess.run([
        *compiler, "-std=c++20", "-Wall", "-Wextra", "-Werror", "-O2", "-pthread",
        "-I", str(MINIOS), str(Path(__file__).with_name("net-queues.cc")),
        str(MINIOS / "drivers/virtio-net.cc"), str(MINIOS / "drivers/device.cc"),
        str(MINIOS / "drivers/driver-bus.cc"), "-o", str(executable),
    ], check=True)
    subprocess.run([executable], check=True)
    executable = Path(build) / "driver-bus-test"
    subprocess.run([
        *compiler, "-std=c++20", "-Wall", "-Wextra", "-Werror", "-I", str(MINIOS),
        str(Path(__file__).with_name("driver-bus.cc")), str(MINIOS / "drivers/device.cc"),
        str(MINIOS / "drivers/driver-bus.cc"), "-o", str(executable),
    ], check=True)
    subprocess.run([executable], check=True)
    print("Driver matching, IRQ routing and managed cleanup: PASS", flush=True)
    executable = Path(build) / "driver-platform-test"
    subprocess.run([
        *compiler, "-std=c++20", "-Wall", "-Wextra", "-Werror", "-I", str(MINIOS),
        str(Path(__file__).with_name("driver-platform.cc")), str(MINIOS / "drivers/device.cc"),
        str(MINIOS / "drivers/driver-bus.cc"), str(MINIOS / "compat/driver/platform.cc"),
        str(MINIOS / "compat/driver/io.cc"), str(MINIOS / "drivers/dma.cc"),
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
    if arch == "riscv64":
        serial = b"platform 2 irq 10 uart16550"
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
    console.command(b"cp greetings copy", b"ok\r\n")
    console.command(b"mv copy moved", b"ok\r\n")
    console.command(b"wc -c moved", b"11 moved\r\n")
    console.command(b"cp moved moved", b"same file\r\n")
    console.command(b"cat moved", b"hello world\r\n")
    console.command(b"rm moved", b"ok\r\n")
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
    console.command(b"cp f15 extra", b"filesystem full\r\n")
    console.command(b"mv f15 renamed", b"ok\r\n")
    console.command(b"mv renamed f15", b"ok\r\n")
    console.command(b"cat f15", b"payload\r\n")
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
        programs = (b"hello sh basename cat cp dirname echo env head ls mkdir mv printf pwd "
                    b"rm rmdir tail tee uname wc").split()
        console.command(b"romls", b"".join(name + b"\r\n" for name in programs))
        console.command(b"run hello", f"hello from {arch} user mode\r\nuser: status 0\r\n".encode())
        machine = {"x64": "x86_64", "x86": "i686", "armv7-thumb": "armv7"}.get(arch, arch)
        console.command(b"run", b"usage: run NAME [ARG ...]\r\n")
        console.command(b"run uname" + b" -n" * 12, b"usage: run NAME [ARG ...]\r\n")
        console.command(b"run basename " + b"x" * 96, b"user: argument too long\r\n")
        console.command(b"run basename " + b"x" * 95, b"x" * 95 + b"\r\nuser: status 0\r\n")
        console.command(b"run uname" + b" -n" * 11, b"minios\r\nuser: status 0\r\n")
        console.command(b"run uname -q", b"usage: uname [-amnrsv]\r\nuser: status 2\r\n")
        check_identity_commands(arch, lambda line, output: console.command(
            b"run " + line, output + b"user: status 0\r\n"), machine)
        console.command(b"run echo 'bad", b"user: invalid quoting\r\n")
        console.command(b"run basename ''", b".\r\nuser: status 0\r\n")
        # The monitor still owns all sixteen RAM pages. Verify rollback,
        # release its fixtures, then repeat the identical pipeline.
        console.command(b"run sh -c 'echo ok | wc -c'",
                        b"sh: pipe (errno 12)\r\nuser: status 126\r\n")
        console.command(b"mem", b"free pages 0/16\r\n")
        for index in range(16):
            name = "recycled" if index == 1 else f"f{index}"
            console.command(f"rm {name}".encode(), b"ok\r\n")
        console.command(b"mem", b"free pages 16/16\r\n")
        console.command(b"run sh -c 'echo ok | wc -c'", b"3\r\nuser: status 0\r\n")
        console.command(b"run sh -c 'exit 42'", b"user: status 42\r\n")
        check_foreground_shell(console, arch, machine)
    console.send(b"halt\r")
    console.expect(b"halt\r\nhalted\r\n")


def check_foreground_shell(console, arch, machine):
    """Exercise each portable utility with inherited descriptors and a live shell."""
    console.send(b"sh\r")
    console.expect(b"sh\r\nsh$ ")

    def command(line, output=b""):
        console.send(line + b"\r")
        console.expect(line + b"\r\n" + output + b"sh$ ")

    check_identity_commands(arch + " sh", command, machine)
    command(b"uname -z", b"usage: uname [-amnrsv]\r\n")
    command(b"echo $?", b"2\r\n")
    command(b"env")
    command(b"pwd", b"/\r\n")
    command(b"mkdir /demo")
    command(b"echo 'one two' > /demo/a")
    command(b"echo three >> /demo/a")
    command(b"cp /demo/a /demo/b")
    command(b"mv /demo/b /demo/c")
    command(b"cat < /demo/c | wc -c", b"14\r\n")
    command(b"head -n 1 /demo/c", b"one two\r\n")
    command(b"tail -n 1 /demo/c", b"three\r\n")
    command(b"printf '%s:%04d\\n' data 8 | tee /demo/d", b"data:0008\r\n")
    command(b"cat /demo/d", b"data:0008\r\n")
    command(b"echo /demo/[ac]", b"/demo/a /demo/c\r\n")
    command(b"rm /demo/a /demo/c /demo/d")
    command(b"ls /demo")
    command(b"rmdir /demo")
    # Exercise many more child images than the reserved frame count.
    # Timings include serial input, launch, pipe transfer and both waits.
    samples = []
    for _ in range(64):
        start = time.monotonic_ns()
        command(b"echo abc | wc -c", b"4\r\n")
        samples.append(time.monotonic_ns() - start)
    print(arch, "shell pipeline ns", samples, flush=True)
    command(b"echo band | cat | wc -c", b"5\r\n")
    console.send(b"exit\r")
    console.expect(b"exit\r\nuser: status 0\r\n" + PROMPT)
    console.command(b"mem", b"free pages 16/16\r\n")
    print(arch, "foreground shell and 18 utilities PASS", flush=True)


def check_identity_commands(arch, command, machine):
    """Exercise the same static binaries from the shell or the foreground monitor."""
    samples = []
    for line, expected in ((b"uname", b"MiniOS"),
                           (b"uname -a", f"MiniOS minios 0.1 MiniOS {machine}".encode()),
                           (b"uname -mn -snn --", f"MiniOS minios {machine}".encode()),
                           (b"basename -- /a//b.c/// .c", b"b"),
                           (b"basename /a/b b", b"b"),
                           (b"dirname /a///b//c////", b"/a///b"),
                           (b"dirname -- //", b"/")):
        start = time.monotonic_ns()
        command(line, expected + b"\r\n")
        samples.append(time.monotonic_ns() - start)
    print(f"{arch} identity commands ns {samples}", flush=True)


def check_shell_status(console):
    """Check interactive, script and sh -c statuses including quoting and pipelines."""
    def command(line, output=b""):
        console.send(line + b"\r")
        console.expect(line + b"\r\n" + output + b"sh$ ")

    command(b"echo $?", b"0\r\n")
    samples = []
    for status in (0, 1, 42, 127, 255):
        start = time.monotonic_ns()
        command(f"sh -c 'exit {status}'".encode())
        command(b'echo $? "${?}"', f"{status} {status}\r\n".encode())
        samples.append(time.monotonic_ns() - start)
    print(f"arm64 shell status ns {samples}", flush=True)

    check_identity_commands("arm64", command, "aarch64")
    command(b"basename ''", b".\r\n")
    command(b"dirname ''", b".\r\n")
    command(b"basename 'a/b c.txt' .txt | wc -c", b"4\r\n")
    command(b"uname -z", b"usage: uname [-amnrsv]\r\n")
    command(b"echo $?", b"2\r\n")
    command(b"uname -- name", b"usage: uname [-amnrsv]\r\n")
    command(b"basename", b"usage: basename string [suffix]\r\n")
    command(b"dirname a b", b"usage: dirname string\r\n")
    command(b"echo $?", b"2\r\n")
    command(b"uname -n", b"minios\r\n")
    command(b"echo $?", b"0\r\n")

    command(b"mkdir /patterns")
    for name in (b"z2", b"a1", b".a3", b"a4", b"a space", b"b*"):
        command(b"echo xyz > '/patterns/" + name + b"'")
    command(b"echo /patterns/[az][[:digit:]]", b"/patterns/a1 /patterns/a4 /patterns/z2\r\n")
    command(b"echo /p?tterns/.a* /patterns/z? /patterns/a[14]",
            b"/patterns/.a3 /patterns/z2 /patterns/a1 /patterns/a4\r\n")
    command(b"""echo '/patterns/a*' "/patterns/?" /patterns/a\\* /patterns/no\\?*""",
            b"/patterns/a* /patterns/? /patterns/a* /patterns/no?*\r\n")
    command(b"""echo "/patterns/a"? /patterns/'b*'* /patterns/absent*""",
            b"/patterns/a1 /patterns/a4 /patterns/b* /patterns/absent*\r\n")
    command(b"cat /patterns/a*s* | wc -c", b"4\r\n")
    command(b"/bin/e?ho /patterns/*", b"/patterns/a space /patterns/a1 /patterns/a4 "
            b"/patterns/b* /patterns/z2\r\n")
    command(b"sh -c 'echo /patterns/a[14]'", b"/patterns/a1 /patterns/a4\r\n")
    command(b"echo 'echo /patterns/z*' > /path-script")
    command(b"sh /path-script", b"/patterns/z2\r\n")
    command(b"set -f")
    command(b"echo /patterns/a[14]", b"/patterns/a[14]\r\n")
    command(b"set +o noglob")
    command(b"echo /patterns/a[14]", b"/patterns/a1 /patterns/a4\r\n")
    command(b"set -o noglob")
    command(b"echo /patterns/z?", b"/patterns/z?\r\n")
    command(b"set +f")
    command(b"sh -fc 'echo /patterns/z?'", b"/patterns/z?\r\n")
    command(b"sh -f /path-script", b"/patterns/z*\r\n")
    command(b"echo /patterns/z?", b"/patterns/z2\r\n")
    command(b"echo /patterns/* /patterns/* /patterns/*", b"sh: invalid command or pipeline\r\n")
    command(b"echo $?", b"2\r\n")
    times = []
    for _ in range(5):
        start = time.monotonic_ns()
        command(b"echo /bin/e?ho", b"/bin/echo\r\n")
        times.append(time.monotonic_ns() - start)
    print(f"arm64 shell expansion ns {times}", flush=True)

    command(b"/missing-status", b"sh: /missing-status (errno 2)\r\n")
    command(b"echo $?", b"127\r\n")
    command(b"/bin/external-data", b"sh: /bin/external-data (errno 13)\r\n")
    command(b"echo $?", b"126\r\n")
    command(b"cat < /missing-status", b"sh: cat (errno 2)\r\n")
    command(b"echo $?", b"1\r\n")
    command(b"sh -c 'exit 003'")
    command(b"   ")
    command(b"# preserve status")
    command(b"""echo "$?" '$?' \\$? x${?}y a#b # ignored""", b"3 $? $? x3y a#b\r\n")
    command(b"sh -c 'exit 12' | sh -c 'exit 73'")
    command(b"echo $?", b"73\r\n")
    command(b"""echo "sh -c 'exit 44'" > /status-check""")
    command(b"echo exit >> /status-check")
    command(b"echo 'echo unreachable' >> /status-check")
    command(b"sh /status-check")
    command(b"echo $?", b"44\r\n")
    command(b"sh -c 'exit 256'", b"sh: usage: exit [0-255]\r\n")
    command(b"echo $?", b"2\r\n")
    command(b"sh -c 'exit -- 99'")
    console.send(b"exit\r")
    # The monitor prints the encoded wait status, including the low signal byte.
    console.expect(f"exit\r\nposix: status {99 << 8}, timer preemptions ".encode())
    if not console.line().isdigit():
        raise AssertionError("Missing timer count after interactive exit")
    console.expect(PROMPT)
    console.send(b"sh\r")
    console.expect(b"sh\r\nsh$ ")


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
    command(b"ls /bin | wc -c", b"196\r\n")
    command(b"printf '%s:%04d\\n' sun 010 moon 0x10", b"sun:0008\r\nmoon:0016\r\n")
    command(b"printf '%2$s %1$s %2$s\\n' a b c d", b"b a b\r\nd c d\r\n")
    command(b"printf '[%s][%d]\\n' x", b"[x][0]\r\n")
    command(b"printf '%b END' 'ok\\n\\cskip' more", b"ok\r\n")
    command(b"printf '[%6.3b]\\n' 'A\\0102CD'", b"[   ABC]\r\n")
    command(b"printf '%b' 'a\\000b' | wc -c", b"3\r\n")
    command(b"printf -- '-%d/%%/\\101\\n' '\"A'", b"-65/%/A\r\n")
    command(b"printf '%d\\n' 12bad 3", b"printf: invalid number '12bad'\r\n12\r\n3\r\n")
    command(b"echo $?", b"1\r\n")
    command(b"printf '%n' unsafe", b"printf: invalid conversion\r\n")
    command(b"echo $?", b"1\r\n")
    command(b"wc /shell-file", b"2 4 20 /shell-file\r\n")
    command(b"wc -wl < /shell-file", b"2 4\r\n")
    command(b"mkdir /copies")
    command(b"cp /shell-file /copies")
    command(b"cp /copies/shell-file /copies/shell-file", b"cp: /copies/shell-file (errno 22)\r\n")
    command(b"echo $?", b"1\r\n")
    command(b"cd /copies")
    command(b"ls", b"shell-file\r\n")
    command(b"head -n 1 shell-file", b"hello | world\r\n")
    command(b"tail -n1 shell-file", b"after\r\n")
    command(b"cat shell-file | tee first second | tail -n 1", b"after\r\n")
    command(b"echo more | tee -a first | wc -w", b"1\r\n")
    command(b"wc -lc first second", b"3 25 first\r\n2 20 second\r\n5 45 total\r\n")
    command(b"rm first second shell-file")
    command(b"rm -f missing")
    command(b"cd /")
    command(b"rmdir /copies")
    command(b"mkdir -p /nested/one/two")
    command(b"mkdir -p /nested/one/two")
    command(b"ls /nested/one", b"two\r\n")
    command(b"rmdir -p /nested/one/two")
    command(b"echo $?", b"0\r\n")
    command(b"box /bin/echo isolated", b"isolated\r\n")
    command(b"box /bin/ls /", b"bin\r\netc\r\n")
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

    # Interrupt between the last echo and the next read, including an empty prompt.
    for fragment in (b"echo discarded", b"", b"x", b"echo cancel"):
        if fragment:
            console.send(fragment)
            console.expect(fragment)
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


def check_external_image(settings, timeout, build, scan_cpus=129, *, posix_only=False):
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

    def compile_cpp(name):
        target_object = directory / (name + "-test.o")
        subprocess.run([
            *compiler, *target, "-std=c++20", "-O2", "-Wall", "-Wextra", "-Werror",
            "-ffreestanding", "-fno-exceptions", "-fno-rtti", "-fno-stack-protector",
            "-fno-pic", "-fno-pie", "-DMINIOS_NATIVE_POSIX", "-I", str(MINIOS), "-c",
            str(Path(__file__).with_name(name + ".cc")), "-o", str(target_object),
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
    def link_dynamic(name, source, *dependencies, pie=False):
        target = directory / name
        flags = ["-pie", "--dynamic-linker=/bin/ld-mini"] if pie else ["-shared", "-soname", name]
        subprocess.run([*linker, *flags, "--hash-style=sysv", "--build-id=none",
                        "-z", "max-page-size=4096", str(compile_c(source, "-fPIC")),
                        *map(str, dependencies), "-o", str(target)], check=True)
        return target

    provider = link_dynamic("provider.so", "tls-provider")
    bridge = link_dynamic("import.so", "tls-import", provider)
    pie = link_dynamic("pie", "pie-entry", bridge, pie=True)
    invalid = directory / "bad-pie"
    invalid.write_bytes(pie.read_bytes().replace(b"/bin/ld-mini", b"/bin/invalid"))
    missing = directory / "missing.so"
    missing.write_bytes(bridge.read_bytes().replace(b"provider.so", b"notfound.so"))
    cycle = directory / "cycle.so"
    cycle.write_bytes(bridge.read_bytes().replace(b"provider.so", b"cycle.so" + bytes(3)))
    kqueues = link_elf("kq-test", compile_c("kqueue"))
    loader = link_elf("dl-test", compile_c("dynamic-loader"))
    program = link_elf("external", compile_c("external"))
    fd_capacity = link_elf("fd-capacity", compile_c("descriptor-capacity"), compile_c("io-ring"))
    events = link_elf("events", compile_c("events", "-DMINIOS_NATIVE_POSIX"))
    bench = link_elf("kernel-bench", compile_c("kernel-bench", "-DMINIOS_NATIVE_POSIX"),
                     compile_c("ring-bench", "-DMINIOS_NATIVE_POSIX"), compile_cpp("timed-queue"),
                     compile_cpp("network-cycle"), compile_cpp("terminal-cycle"),
                     compile_cpp("resource-cycle"))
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
    queues = link_elf("block-queues", compile_c("block-queues"))
    ipv6 = link_elf("ipv6-test", compile_c("ipv6"))
    cancel = link_elf("cancel-test", compile_c("cancel"))
    volumes = link_elf("mount-test", compile_c("mount"))
    writeback = link_elf("mapping-writeback", compile_cpp("mapping-writeback"))
    file_dma = link_elf("file-dma", compile_c("file-dma"))
    suspend = link_elf("suspend", compile_cpp("suspend"))
    containers = link_elf("containers", compile_c("container"))
    launch = link_elf("launch", compile_cpp("launch"), directory / "user" / "crt.o")
    netposix = link_elf("net-posix", compile_cpp("net-posix"), directory / "user" / "crt.o")
    ipc = link_elf("ipc", compile_cpp("ipc"), directory / "user" / "crt.o")
    group = link_elf("pthread-group", compile_c("pthread-group"))
    posix_ready = link_elf("posix-ready", compile_c("posix-ready"),
                           compile_cpp("directory-threads"))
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
        "--file", "provider.so", str(provider), "--file", "import.so", str(bridge),
        "--file", "missing.so", str(missing), "--file", "cycle.so", str(cycle),
        "--elf", "pie", str(pie), "--elf", "bad-pie", str(invalid),
        "--elf", "pty-check", str(pty),
        "--elf", "symlink-check", str(links),
        "--elf", "fs-capacity", str(filesystem),
        "--elf", "ipv6-test", str(ipv6),
        "--elf", "cancel-test", str(cancel),
        "--elf", "mount-test", str(volumes), "--elf", "writeback", str(writeback),
        "--elf", "file-dma", str(file_dma), "--elf", "block-queues", str(queues),
        "--elf", "suspend", str(suspend),
        "--elf", "containers", str(containers),
        "--elf", "net-posix", str(netposix), "--elf", "ipc", str(ipc),
        "--elf", "launch", str(launch), "--elf", "pthread-group", str(group),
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
        check_shell_status(console)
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
        console.send(b"net-posix\r")
        console.expect(b"net-posix\r\n")
        for operation in ("net-database", "addrinfo", "dual-dns", "reverse-dns", "tcp-message", "socket-expiry"):
            samples = [int(console.line()) for _ in range(5)]
            if min(samples) <= 0:
                raise AssertionError(samples)
            print(f"arm64 {operation} ns {samples}", flush=True)
        console.expect(b"network OK\r\nsh$ ")
        console.send(b"ipc\r")
        console.expect(b"ipc\r\n")
        for operation in ("environment", "shared-memory", "queue-wait", "resident-limit",
                          "pin-limit", "nice-limit", "file-lock-limit", "core-limit",
                          "descriptor-inheritance"):
            samples = [int(console.line()) for _ in range(5)]
            if min(samples) <= 0:
                raise AssertionError(samples)
            print(f"arm64 {operation} ns {samples}", flush=True)
        console.expect(b"ipc OK\r\nsh$ ")
        console.send(b"launch\r")
        console.expect(b"launch\r\n")
        for operation in ("spawnp", "fork-execvp"):
            samples = [int(console.line()) for _ in range(5)]
            if min(samples) <= 0:
                raise AssertionError(samples)
            print(f"arm64 {operation} ns {samples}", flush=True)
        console.expect(b"launch OK\r\nsh$ ")
        console.send(b"posix-ready\r")
        console.expect(b"posix-ready\r\n")
        report = console.line()
        if report + b"\r\n" != POSIX_READY_REPORT:
            raise AssertionError(f"Unexpected POSIX probe result {report!r}")
        console.expect(b"sh$ ")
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

    check_pthread_group(settings, timeout, build)
    if posix_only:
        for cores in (1, 4):
            boot((*settings, f"SYSTEM_IMAGE={image}", f"SMP={cores}", "MEMORY=8M"),
                 "run-command", timeout, check)
            print(f"arm64 POSIX subset SMP={cores} 8 MiB: PASS", flush=True)
        return

    boot((*settings, f"SYSTEM_IMAGE={image}"), "run-command", timeout, check)
    print("arm64 native POSIX descriptors, mutexes, condition deadlines, semaphores, thread detach and spawn: PASS",
          flush=True)

    def check_stats(console, capacity=False, queries=False, rotations=False, mappings=False, paging=False):
        console.send(b"stats\r")
        console.expect(b"stats\r\n")
        for kind in (b"kernel frames", b"descriptors"):
            console.expect(kind + b" live 0 peak ")
            peak, failed, errors = console.line().split()
            if failed != b"failed" or not errors.isdigit():
                raise AssertionError("Missing resource counters")
            if capacity and kind == b"descriptors" and (int(peak) < 1024 or not int(errors)):
                raise AssertionError("Descriptor pressure was not accounted")
        console.expect(b"paging packed ")
        counters = console.line().split()
        if paging:
            # One pre-synchronization pageout plus five timed batches of 32.
            both = (1 + 5 * 32) * 8
            # The warmup and 20 children each restore four of eight packed pages.
            packed = both + 21 * 8
            restored = both + 21 * 4
            if (int(counters[0]) != packed or int(counters[2]) != restored or
                    counters[1::2] != [b"restored", b"reclaimed", b"cross-process", b"automatic", b"mean-ns"]):
                raise AssertionError(f"Unexpected page turnover: {counters}")
            print(f"arm64 compressed paging: {packed} evicted, {restored} restored", flush=True)
        console.expect(b"workers online ")
        workers = console.line().split()
        if queries and int(workers[workers.index(b"masks") + 1]) < 4:
            raise AssertionError(f"No worker completed the signal mask checks: {workers}")
        if queries and (int(workers[0]) != 1 or not int(workers[2]) or not int(workers[-1])):
            raise AssertionError("Local worker execution counters did not advance")
        if mappings:
            print("arm64 worker statistics", b" ".join(workers).decode(), flush=True)
            reads = int(workers[workers.index(b"preads") + 1])
            if not reads:
                raise AssertionError(f"No worker completed pread: {workers}")
            parks = int(workers[workers.index(b"parks") + 1])
            if not parks:
                raise AssertionError(f"No worker queued a private futex wait: {workers}")
            print(f"arm64 SMP: {reads} worker preads, {parks} worker futex waits", flush=True)
            returned = int(workers[workers.index(b"returned") + 1])
            if not returned:
                raise AssertionError(f"No completed yield transferred to the global queue: {workers}")
            print(f"arm64 SMP: {returned} completed yields returned to global scheduling", flush=True)
            masks = int(workers[workers.index(b"masks") + 1])
            if masks < 1000:
                raise AssertionError(f"Worker-local mask operations missing: {workers}")
            calls = int(workers[workers.index(b"mappings") + 1])
            if calls < 1000:
                raise AssertionError(f"Missing parallel page operations: {workers}")
            print(f"arm64 SMP: {calls} private page syscalls on workers", flush=True)
        if rotations:
            turns = int(workers[workers.index(b"rotations") + 1])
            yields = int(workers[workers.index(b"yields") + 1])
            if not turns or not yields:
                raise AssertionError(f"No local scheduling under contention: {workers}")
            balances = int(workers[workers.index(b"balances") + 1])
            returned = int(workers[workers.index(b"returned") + 1])
            print(f"arm64 SMP: {turns} worker switches, {yields} yields ({returned} returned), "
                  f"{balances} idle requests served", flush=True)
        console.expect(PROMPT)
        return workers

    def check_events(console, pressure):
        expect_arm64_boot(console, False)
        run_events(console, pressure)

    def run_events(console, pressure):
        console.send(b"sh\r")
        console.expect(b"sh\r\nsh$ ")
        console.send(b"events\r")
        console.expect(b"events\r\nevents OK\r\nsh$ ")

        console.send(b"kq-test\r")
        console.expect(b"kq-test\r\ninput ready\r\n")
        console.send(b"z\r")
        console.expect(b"kqueue OK\r\nsh$ ")
        started = time.monotonic_ns()
        console.send(b"dl-test\r")
        console.expect(b"dl-test\r\nshared object OK\r\nsh$ ")
        print(f"arm64 PIE, dependencies and TLS: {time.monotonic_ns() - started} ns", flush=True)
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
    print("arm64 UDP: receive budgets, system defaults, overflow, shrink and recovery: PASS", flush=True)
    print("arm64 UNIX socketpair, pathname listeners, fork, SCM_RIGHTS, truncation and readiness: PASS", flush=True)
    print("arm64 local shared object loading, relocations, symbol resolution and unload: PASS", flush=True)
    print("arm64 kqueue filters, descriptor sources, select, epoll and ring integration: PASS", flush=True)
    print("arm64 epoll, timerfd, eventfd, io_uring, pipe and local stream splice, tee and IPv6 UDP loopback: PASS", flush=True)
    print("arm64 io_uring eventfd registration, fixed buffers, chains, FIFO, cancellation, alias close, fork and rollback: PASS",
          flush=True)
    print("arm64 ELF image bounds, BSS page sharing and recovery at 8 MiB: PASS", flush=True)
    print("arm64 io_uring 32768 SQ, 65536 CQ, full queue and wraparound: PASS", flush=True)
    print("arm64 1024 iovecs, FSIZE, AS, shared file pages, pipe sizing, 64 listeners and 16 PTYs: PASS", flush=True)
    print("arm64 4097 descriptors, sparse fd 1048575, adjustable NOFILE, sparse 32 MiB mapping, shared semaphores, UDP and resource recovery: PASS",
          flush=True)

    def check_kernel_bench(console, cores=1):
        """Validate the workloads, not a timing threshold tied to this host."""
        expect_arm64_boot(console, False)
        console.send(b"sh\r")
        console.expect(b"sh\r\nsh$ ")
        console.send(b"exec kernel-bench\r")
        console.expect(b"exec kernel-bench\r\n")
        for label in (*KERNEL_WORKLOADS, "named-semaphore-cycle"):
            report = console.line()
            name, _, result = report.partition(b" ")
            if name != label.encode() or not result.isdigit() or not int(result):
                raise AssertionError(f"Expected {label}, received {report!r}")
            print(f"arm64 QEMU SMP={cores} 8 MiB {label}: {int(result)} ns/op", flush=True)
        console.expect(b"posix: status 0, timer preemptions ")
        if not console.line().isdigit():
            raise AssertionError("Kernel benchmark did not exit normally")
        console.expect(PROMPT)

        check_stats(console, mappings=cores > 1, paging=True)
        if cores > 1:
            # Reuse the same machine, including every worker's returned frames.
            run_events(console, True)
            print("arm64 SMP: 8 MiB exhaustion, rollback and frame recovery: PASS", flush=True)

    boot((*settings, f"SYSTEM_IMAGE={image}", "SMP=1", "MEMORY=8M"),
         "run-command", timeout, check_kernel_bench)
    # Vary worker timing across cold boots. Single-page churn must leave room
    # for process records during the seven-child burst on the 8 MiB machine.
    for _ in range(3):
        boot((*settings, f"SYSTEM_IMAGE={image}", "SMP=4", "GIC=3", "MEMORY=8M"),
             "run-command", timeout, lambda console: check_kernel_bench(console, 4))

    check_cancel(settings, timeout, build)
    check_mounts(settings, timeout, build)
    check_mapping_writeback(settings, timeout, build)
    check_block_queues(settings, timeout, build)

    def check_suspend(console, cores, reload):
        expect_arm64_boot(console, False)
        console.send(b"sh\r")
        console.expect(b"sh\r\nsh$ ")
        command = b"exec suspend reload" if reload else b"exec suspend"
        start = time.monotonic_ns()
        console.send(command + b"\r")
        console.expect(command + b"\r\nsuspend OK\r\nposix: status 0, timer preemptions ")
        elapsed = time.monotonic_ns() - start
        if not console.line().isdigit():
            raise AssertionError("Incomplete resume")
        console.expect(PROMPT)
        print(f"arm64 suspend SMP={cores} reload={reload} elapsed {elapsed} ns", flush=True)

    for cores in (1, 4):
        volume = directory / "suspend.raw"
        options = (*settings, f"SYSTEM_IMAGE={image}", f"DISK={volume}",
                   f"SMP={cores}", "GIC=3", "MEMORY=8M")
        # Each pair uses a clean disk and a cold reboot onto the same written bytes.
        for _ in range(5):
            volume.write_bytes(bytes(1024 * 1024))
            for reload in (False, True):
                boot(options, "run-disk-command", timeout,
                     lambda console: check_suspend(console, cores, reload))

    def check_containers(console, cores, reload):
        expect_arm64_boot(console, False)
        console.send(b"sh\r")
        console.expect(b"sh\r\nsh$ ")
        command = b"exec containers reload" if reload else b"exec containers"
        start = time.monotonic_ns()
        console.send(command + b"\r")
        console.expect(command + b"\r\ncontainers OK\r\nposix: status 0, timer preemptions ")
        elapsed = time.monotonic_ns() - start
        if not console.line().isdigit():
            raise AssertionError("Container process did not exit")
        console.expect(PROMPT)
        print(f"arm64 containers SMP={cores} reload={reload} elapsed {elapsed} ns", flush=True)

    for cores in (1, 4):
        volume = directory / "container.raw"
        volume.write_bytes(bytes(1024 * 1024))
        options = (*settings, f"SYSTEM_IMAGE={image}", f"DISK={volume}",
                   f"SMP={cores}", "GIC=3", "MEMORY=8M")
        for reload in (False, True):
            boot(options, "run-disk-command", timeout,
                 lambda console: check_containers(console, cores, reload))

    def check_profile(console, cores, enabled=True):
        expect_arm64_boot(console, False)
        console.command(b"profile", b"profile off\r\n")
        if enabled:
            console.command(b"profile on", b"profile on\r\n")
        console.send(b"sh\r")
        console.expect(b"sh\r\nsh$ ")
        start = time.monotonic_ns()
        console.send(b"exec fs-capacity dirty\r")
        console.expect(b"exec fs-capacity dirty\r\ndirty pages committed\r\n")
        elapsed = time.monotonic_ns() - start
        console.expect(b"posix: status 0, timer preemptions ")
        console.line()
        console.expect(PROMPT)
        print(f"arm64 profile SMP={cores} enabled={enabled} elapsed {elapsed} ns", flush=True)
        if not enabled:
            console.command(b"profile", b"profile off\r\n")
            return

        def read_profile(empty):
            console.send(b"profile show\r")
            console.expect(b"profile show\r\nprofile dispatches ")
            calls = int(console.line().split()[0])
            samples = 0
            while True:
                line = console.line()
                if line.startswith(b"latency "):
                    break
                name, index, kind, count, label, mean = line.split()
                if (name, kind, label) != (b"svc", b"samples", b"mean-ns") or not mean.isdigit():
                    raise AssertionError(line)
                samples += int(count)
            if (empty and (calls or samples)) or (not empty and not 0 < samples < calls):
                raise AssertionError((calls, samples))
            if not empty:
                print(f"arm64 profile samples {samples} of {calls}", flush=True)
            for channel, minimum in ((b"read", 2050), (b"write", 2049), (b"sync", 8), (b"device", 8)):
                row = console.line().split()
                bins = list(map(int, row[1:9]))
                errors, parked = int(row[10]), int(row[12])
                if row[0] != channel or len(bins) != 8 or row[9::2] != [b"errors", b"parked"]:
                    raise AssertionError(row)
                if empty:
                    if sum(bins) or errors or parked:
                        raise AssertionError(row)
                    continue
                print("arm64 latency", b" ".join(row).decode(), flush=True)
                if sum(bins) < minimum or (channel == b"read" and not (bins[-1] and errors and parked)):
                    raise AssertionError(row)
            console.expect(PROMPT)

        read_profile(False)
        console.command(b"profile reset", b"profile on\r\n")
        read_profile(True)
        console.command(b"profile off", b"profile off\r\n")
        console.command(b"profile", b"profile off\r\n")

    def check_recovered_pages(console):
        expect_arm64_boot(console, False)
        console.send(b"sh\r")
        console.expect(b"sh\r\nsh$ ")
        console.send(b"exec fs-capacity reload\r")
        console.expect(b"exec fs-capacity reload\r\ndirty pages recovered\r\nposix: status 0, ")

    for cores in (1, 4):
        dirty_disk = directory / "writeback.raw"
        dirty_settings = (*settings, f"SYSTEM_IMAGE={image}", f"DISK={dirty_disk}",
                          f"SMP={cores}", "GIC=3", "MEMORY=8M")
        for enabled in (False, True):
            dirty_disk.write_bytes(bytes(1024 * 1024))
            boot(dirty_settings, "run-disk-command", timeout,
                 lambda console: check_profile(console, cores, enabled))
        boot(dirty_settings, "run-disk-command", timeout, check_recovered_pages)
    print("arm64 dirty pages, syscall sampling and latency distributions: PASS", flush=True)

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
        ("8M", 1, b"task-capacity grow"),
        ("8M", 1, b"task-capacity swap"),
        ("8M", 4, b"task-capacity swap"),
        ("8M", 1, b"task-capacity remote"),
        ("8M", 4, b"task-capacity remote"),
        ("8M", 8, b"task-capacity remote"),
        ("8M", 1, b"task-capacity idle"),
        ("8M", 4, b"task-capacity idle"),
        ("8M", 8, b"task-capacity idle"),
        ("16M", 2, b"task-capacity 32 96"),
        ("128M", 4, b"task-capacity 512 512"),
    ):
        boot((*settings, f"SYSTEM_IMAGE={image}", f"MEMORY={memory}", f"SMP={cores}"),
             "run-command", timeout, lambda console: check_task_capacity(console, command))
    print("arm64 compressed swap: pressure, page-in, fork and frame recovery on 1 and 4 CPUs: PASS",
          flush=True)
    print("arm64 explicit and automatic cross-process reclaim, zeroing and exit recovery on 1, 4 and 8 CPUs: PASS", flush=True)
    print("arm64 task scaling: 8 MiB expansion, timed waits, exhaustion recovery, 32+96 and 512+512 live tasks: PASS",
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

    check_common_slices(settings, timeout, build)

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
    print("arm64 SMP: worker-local identity, resource limits, signal masks and clock syscalls: PASS", flush=True)

    def check_worker_queues(console):
        console.expect(b"MiniOS arm64\r\n" + PROMPT)
        console.send(b"sh\r")
        console.expect(b"sh\r\nsh$ ")
        console.send(b"exec smp rotate 48\r")
        console.expect(b"exec smp rotate 48\r\nsmp: local run queues and register isolation OK\r\n"
                       b"posix: status 0, timer preemptions ")
        if int(console.line()) < 1:
            raise AssertionError("No timer preemption with 48 workers on four CPUs")
        console.expect(PROMPT)
        check_stats(console, rotations=True)

    boot((*settings, f"SYSTEM_IMAGE={image}", "SMP=4", "GIC=3"), "run-command",
         max(timeout, 15), check_worker_queues)
    print("arm64 SMP: 48 threads on four CPUs, TLS, FP/SIMD and local yield: PASS", flush=True)

    def check_balance(console, migrate=False, spread=0):
        expect_arm64_boot(console, False)
        console.send(b"sh\r")
        console.expect(b"sh\r\nsh$ ")
        mode = b"spread" if spread else b"migrate" if migrate else b"balance"
        command = b"exec smp " + mode
        console.send(command + b"\r")
        console.expect(command + b"\r\n")
        if spread:
            count, label = console.line().split()
            if label != b"participants" or not 13 <= int(count) <= 22 or (spread == 16 and int(count) != 22):
                raise AssertionError(f"Unexpected migration workload: {count} {label}")
            print(f"arm64 SMP: {spread} MiB, eight rounds with {int(count)} threads", flush=True)
        console.expect(b"smp: idle CPU resumed queued threads OK\r\n"
                       b"posix: status 0, timer preemptions ")
        if not console.line().isdigit():
            raise AssertionError("Idle CPU test did not exit normally")
        console.expect(PROMPT)
        workers = check_stats(console)
        if migrate or spread:
            moved = int(workers[workers.index(b"migrations") + 1])
            if not moved:
                raise AssertionError(f"No direct transfers: {workers}")
            peak = int(workers[workers.index(b"batch-peak") + 1])
            if spread and peak < 2:
                raise AssertionError(f"No concurrent destinations in one dispatch: {workers}")
            print(f"arm64 SMP: {moved} direct worker migrations, peak {peak} per batch", flush=True)
            return
        served = int(workers[workers.index(b"balances") + 1])
        if not served:
            raise AssertionError(f"No early handoff to the idle CPU: {workers}")
        print(f"arm64 SMP: {served} idle requests served on two CPUs", flush=True)

    boot((*settings, f"SYSTEM_IMAGE={image}", "SMP=2", "GIC=3", "MEMORY=8M"),
         "run-command", timeout, check_balance)

    for version in (2, 3):
        boot((*settings, f"SYSTEM_IMAGE={image}", "SMP=4", f"GIC={version}", "MEMORY=8M"),
             "run-command", timeout, lambda console: check_balance(console, True))

    for memory in (8, 16):
        boot((*settings, f"SYSTEM_IMAGE={image}", "SMP=8", "GIC=3", f"MEMORY={memory}M"),
             "run-command", max(timeout, 20), lambda console: check_balance(console, spread=memory))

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
    cores = scan_cpus
    boot((*settings, f"SYSTEM_IMAGE={image}", f"SMP={cores}", "GIC=3"),
         "run-command", max(timeout, 10 + cores // 24),
         lambda console: check_dispatched_cpus(console, cores))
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
    console.expect(command + b"\r\n")
    if arguments == b"task-capacity swap":
        # The child deliberately reads a PROT_NONE compressed page.
        console.expect(b"posix: user fault pid ")
        if not console.line().isdigit():
            raise AssertionError("Missing protected-page child PID")
    console.expect(TASK_CAPACITY_REPORT + b"posix: status 0, timer preemptions ")
    if not console.line().isdigit():
        raise AssertionError("The task-capacity probe did not exit cleanly")
    console.expect(PROMPT)
    if arguments in (b"task-capacity swap", b"task-capacity remote", b"task-capacity idle"):
        console.send(b"stats\r")
        console.through(b"paging packed ")
        counters = console.line().split()
        # Two donors provide six frames per round. The final round releases
        # the compressed pages on exit/unmap without restoring them.
        remote = arguments != b"task-capacity swap"
        automatic = arguments == b"task-capacity idle"
        expected = [36, 24, 18, 18] if remote else [18, 15, 6, 0]
        if list(map(int, counters[:9:2])) != expected + [18 if automatic else 0] or (
            remote and not int(counters[10])
        ):
            raise AssertionError(f"Unexpected pressure reclaim count: {counters}")
        print("arm64 pressure counters", b" ".join(counters).decode(), flush=True)
        console.through(PROMPT)


def check_dhcp_dns(settings, timeout, uefi):
    """Negotiate a nondefault subnet and resolve a compressed alias over the VirtIO NIC."""
    network = (
        "NETWORK_CIDR=172.23.50.0/25", "NETWORK_GATEWAY=172.23.50.1",
        "NETWORK_DNS=172.23.50.2", "NETWORK_LEASE=172.23.50.21",
    )
    name = b"\x06minios\x04test\x00"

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
            for kind, option, expected in ((1, "", "192.0.2.42"), (28, "-6 ", "2001:db8::42")):
                question = name + struct.pack("!HH", kind, 1)
                packed = socket.inet_pton(socket.AF_INET if kind == 1 else socket.AF_INET6, expected)
                console.send(b"sh\r")
                console.expect(b"sh\r\nsh$ ")
                command = f"exec host {option}MiNiOS.test. 172.23.50.1 {port}".encode()
                console.send(command + b"\r")
                console.expect(command + b"\r\n")
                query, peer = resolver.recvfrom(1024)
                if query[2:12] != struct.pack("!5H", 0x0100, 1, 0, 0, 0) or query[12:] != question:
                    raise AssertionError(f"Unexpected DNS question {query!r}")

                def record(owner, kind, data):
                    return owner + struct.pack("!HHIH", kind, 1, 60, len(data)) + data

                # The answer owner points into the compressed CNAME target.
                reference = b"\xc0\x0c"
                alias = b"\x04edge\xc0\x13"
                alias_offset = 12 + len(question) + 12
                alias_reference = struct.pack("!H", 0xc000 | alias_offset)
                answers = record(reference, 5, alias)
                answers += record(b"\x09unrelated\xc0\x13", 1, bytes((192, 0, 2, 99)))
                answers += record(alias_reference, kind, packed)
                answers += record(alias_reference, kind, packed)
                answers += record(alias_reference, 1 if kind == 28 else 28, bytes(4 if kind == 28 else 16))
                response = struct.pack("!5H", 0x8180, 1, 5, 0, 0) + question + answers
                resolver.sendto(bytes((query[0] ^ 0xff, query[1])) + response, peer)
                wrong = name + struct.pack("!HH", 1 if kind == 28 else 28, 1)
                resolver.sendto(query[:2] + response.replace(question, wrong, 1), peer)
                malformed = struct.pack("!5H", 0x8180, 1, 2, 0, 0) + question
                malformed += record(reference, kind, bytes(len(packed))) + record(reference, kind, packed[1:])
                resolver.sendto(query[:2] + malformed, peer)
                resolver.sendto(query[:2] + response, peer)
                console.expect(expected.encode() + b"\r\nposix: status 0, timer preemptions 0\r\n" + PROMPT)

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
                console.expect(expected.encode() + b"\r\nposix: status 0, timer preemptions 0\r\n" + PROMPT)


        launch = "run-uefi-system-command" if uefi else "run-net-command"
        boot((*settings, *network, *forwards), launch, max(timeout, 15) if uefi else timeout, check)
    print("arm64 DHCP nondefault subnet, resolver files, DNS A/AAAA, CNAME and TCP fallback: PASS", flush=True)


def check_common_slices(settings, timeout, build):
    """Run the same six-thread workload as the foreground SMP ports."""
    image = Path(build) / "arm64" / "expanded.img"
    for cores in (1, 2, 4):
        def check(console):
            expect_arm64_boot(console, False)
            for program in ("parallel", "compute"):
                samples = []
                for _ in range(5):
                    console.send(b"sh\r")
                    console.expect(b"sh\r\nsh$ ")
                    start = time.monotonic_ns()
                    console.send(f"exec smp {program}\r".encode())
                    console.expect(f"exec smp {program}\r\nposix: status 0, timer preemptions ".encode())
                    console.line()
                    console.expect(PROMPT)
                    samples.append(time.monotonic_ns() - start)
                print(f"arm64 SMP={cores} {program} ns {samples}", flush=True)

        boot((*settings, f"SYSTEM_IMAGE={image}", "MEMORY=8M", f"SMP={cores}", "GIC=3"),
             "run-command", timeout, check)


def check_pthread_group(settings, timeout, build):
    """Run six participants through repeated reader and writer phases."""
    image = Path(build) / "arm64" / "expanded.img"
    for cores in (1, 4):
        def check(console):
            expect_arm64_boot(console, False)
            console.send(b"sh\r")
            console.expect(b"sh\r\nsh$ ")
            console.send(b"exec pthread-group\r")
            console.expect(b"exec pthread-group\r\n")
            samples = [int(console.line()) for _ in range(5)]
            forks = [int(console.line()) for _ in range(5)]
            if min(forks) <= 0:
                raise AssertionError(forks)
            print(f"arm64 SMP={cores} atfork ns {forks}", flush=True)
            if min(samples) <= 0:
                raise AssertionError(samples)
            console.expect(b"posix: status 0, timer preemptions ")
            console.line()
            console.expect(PROMPT)
            print(f"arm64 SMP={cores} pthread-group ns {samples}", flush=True)

        boot((*settings, f"SYSTEM_IMAGE={image}", "MEMORY=8M", f"SMP={cores}", "GIC=3"),
             "run-command", timeout, check)


def check_cancel(settings, timeout, build):
    """Exercise blocked, deferred and asynchronous cancellation on independent boots."""
    image = Path(build) / "arm64" / "expanded.img"
    for cores in (1, 4):
        def check(console):
            expect_arm64_boot(console, False)
            samples = []
            for _ in range(5):
                console.send(b"sh\r")
                console.expect(b"sh\r\nsh$ ")
                start = time.monotonic_ns()
                console.send(b"exec cancel-test\r")
                console.expect(b"exec cancel-test\r\n")
                console.expect(b"posix: status 0, timer preemptions ")
                console.line()
                console.expect(PROMPT)
                samples.append(time.monotonic_ns() - start)
            print(f"arm64 SMP={cores} cancel ns {samples}", flush=True)

        boot((*settings, f"SYSTEM_IMAGE={image}", "MEMORY=8M", f"SMP={cores}", "GIC=3"),
             "run-command", timeout, check)


def committed_mapping(raw):
    """Read the newest intact snapshot of the initially empty writeback disk."""
    revision = 0
    matches = False
    for sector in (290, 809):
        offset = sector * 512
        magic, generation, checksum, header_crc = struct.unpack_from("<8sQII", raw, offset)
        if magic != b"MINIOFS2" or generation <= revision:
            continue
        if zlib.crc32(raw[offset:offset + 20]) != header_crc:
            continue

        # Snapshot version two packs file bytes in the order of its 64 inodes.
        start = offset + 512
        payload = start + 64 * 48
        used = 0
        value = None
        for record in range(start, payload, 48):
            size, position, parent, _, kind, linked, name = struct.unpack_from(
                "<IIHHBB32s", raw, record)
            if position != (used if size else 0) or size > 256 * 1024 - used:
                break
            if (kind == 1 and linked == 1 and parent == 0 and
                    name.split(b"\0", 1)[0] == b"writeback-probe"):
                value = raw[payload + position:payload + position + size]
            used += size
        else:
            if zlib.crc32(raw[start:payload + used]) == checksum:
                revision = generation
                matches = value == b"mapped-value-807261".ljust(4096, b"\0")
    return revision if matches else 0


def check_incomplete_mapping(raw):
    """Verify that stale payload bytes alone never authorize a reboot."""
    damaged = bytearray(raw)
    payload = damaged.index(b"mapped-value-807261")
    slot = (290 if payload < 809 * 512 else 809) * 512
    header = damaged[slot:slot + 512]
    damaged[slot:slot + 512] = bytes(512)
    if committed_mapping(damaged):
        raise AssertionError("Accepted payload before its commit")
    damaged[slot:slot + 512] = header
    damaged[slot + 20] ^= 1
    if committed_mapping(damaged):
        raise AssertionError("Accepted a damaged commit checksum")
    damaged[slot + 20] ^= 1
    damaged[payload + 3000] ^= 1
    if committed_mapping(damaged):
        raise AssertionError("Accepted a changed file tail")


def check_mapping_writeback(settings, timeout, build):
    """Observe a commit while the writer stays alive and reload it on a second boot."""
    image = Path(build) / "arm64" / "expanded.img"
    volume = Path(build) / "mapping.raw"
    for cores in (1, 4):
        volume.write_bytes(bytes(1024 * 1024))
        options = (*settings, f"DISK={volume}", f"SYSTEM_IMAGE={image}", "MEMORY=8M",
                   f"SMP={cores}", "GIC=3")

        def launch(console):
            expect_arm64_boot(console, False)
            console.send(b"sh\r")
            console.expect(b"sh\r\nsh$ ")
            console.send(b"exec writeback\r")
            console.expect(b"exec writeback\r\n")

        def publish(console):
            launch(console)
            console.expect(b"writeback: issuing request\r\n")
            start = time.monotonic_ns()
            deadline = time.monotonic() + timeout
            while time.monotonic() < deadline:
                raw = volume.read_bytes()
                if b"hidden-value-563042" in raw:
                    raise AssertionError("Private mapping reached the disk")
                # Data sectors precede the commit header. Stopping at the first
                # payload byte can correctly recover the previous generation.
                if generation := committed_mapping(raw):
                    elapsed = time.monotonic_ns() - start
                    print(f"arm64 SMP={cores} async commit {generation} observed ns {elapsed}",
                          flush=True)
                    check_incomplete_mapping(raw)
                    return
                time.sleep(0.001)
            raise AssertionError("No intact snapshot contained the asynchronous write")

        def recover(console):
            launch(console)
            console.expect(b"posix: status 0, timer preemptions ")
            console.line()
            console.expect(PROMPT)

        boot(options, "run-disk-command", timeout, publish)
        boot(options, "run-disk-command", timeout, recover)
        print(f"arm64 SMP={cores} async mapping recovery: PASS", flush=True)


def check_mounts(settings, timeout, build):
    """Commit a mounted tree, then reload the same disk in a new machine."""
    image = Path(build) / "arm64" / "expanded.img"
    volume = Path(build) / "mount-test.raw"
    for cores in (1, 4):
        volume.write_bytes(bytes(1024 * 1024))
        for restart in (False, True):
            def check(console):
                expect_arm64_boot(console, False)
                console.send(b"sh\r")
                console.expect(b"sh\r\nsh$ ")
                console.send(b"exec mount-test\r")
                console.expect(b"exec mount-test\r\n")
                if restart:
                    samples = [int(console.line()) for _ in range(10)]
                    if min(samples) <= 0:
                        raise AssertionError(samples)
                    print(f"arm64 mount SMP={cores} minivol ns {samples[:5]} tmpfs ns {samples[5:]}",
                          flush=True)
                console.expect(b"posix: status 0, timer preemptions ")
                console.line()
                console.expect(PROMPT)

            boot((*settings, f"DISK={volume}", f"SYSTEM_IMAGE={image}", "MEMORY=8M",
                  f"SMP={cores}", "GIC=3"), "run-disk-command", timeout, check)


def check_block_queues(settings, timeout, build):
    """Require actual asynchronous completions on every negotiated queue."""
    image = Path(build) / "arm64" / "expanded.img"
    volume = Path(build) / "queues.raw"
    for cores, queues in ((1, 1), (4, 1), (4, 4)):
        volume.write_bytes(bytes(1024 * 1024))

        def check(console):
            expect_arm64_boot(console, False)
            console.send(b"sh\r")
            console.expect(b"sh\r\nsh$ ")
            console.send(b"exec block-queues\r")
            console.expect(b"exec block-queues\r\n")
            samples = [int(console.line()) for _ in range(5)]
            console.expect(b"posix: status 0, timer preemptions ")
            console.line()
            console.expect(PROMPT)
            console.send(b"block-queues\r")
            console.expect(b"block-queues\r\nblock completions ")
            counts = list(map(int, console.line().split()))
            console.expect(PROMPT)
            expected = 32 * (1 + 5 * 32) + 2 + 8
            if (len(counts) != queues or sum(counts) != expected or
                    max(counts) - min(counts) > 1 or min(samples) <= 0):
                raise AssertionError((counts, samples))
            print(f"arm64 disk SMP={cores} queues={queues} completed {counts} ns/read {samples}",
                  flush=True)

        boot((*settings, f"DISK={volume}", f"SYSTEM_IMAGE={image}", "MEMORY=8M",
              f"SMP={cores}", f"BLOCK_QUEUES={queues}"), "run-disk-command", timeout, check)


def check_file_dma(settings, timeout, build):
    """Exercise block-to-NIC DMA across sector boundaries and several queue wraps."""
    image = Path(build) / "arm64" / "expanded.img"
    disk = Path(build) / "dma-test.raw"
    content = bytes((i * 29 + (i >> 8)) & 255 for i in range(2048))
    sizes = (1, 17, 511, 512, 513, 1024)
    for cores in (1, 4):
        disk.write_bytes(bytes(1024 * 1024))
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as reservation:
            reservation.bind(("127.0.0.1", 0))
            port = reservation.getsockname()[1]
        with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as reservation:
            reservation.bind(("127.0.0.1", 0))
            tcp_port = reservation.getsockname()[1]

        def check(console):
            expect_arm64_boot(console, False)
            wait_ipv4(console, "10.0.2.15", "255.255.255.0", "10.0.2.2", "10.0.2.3")
            console.send(b"sh\r")
            console.expect(b"sh\r\nsh$ ")
            console.send(b"exec file-dma\r")
            console.expect(b"exec file-dma\r\ndma ready\r\n")
            with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as client:
                client.settimeout(min(5, timeout))
                samples = []
                for i in range(24):
                    offset = (i * 137 + 488) % 1024
                    expected = content[offset:offset + sizes[i % len(sizes)]]
                    started = time.monotonic_ns()
                    client.sendto(bytes([i]), ("127.0.0.1", port))
                    received, _ = client.recvfrom(2048)
                    samples.append(time.monotonic_ns() - started)
                    if received != expected:
                        raise AssertionError((i, len(received), len(expected)))
            console.expect(b"dma done\r\nposix: status 0, timer preemptions ")
            console.line()
            console.expect(PROMPT)
            print(f"arm64 file DMA SMP={cores} round trips ns {samples}", flush=True)

        boot((*settings, f"SYSTEM_IMAGE={image}", f"DISK={disk}", "MEMORY=8M",
              f"SMP={cores}", f"UDP_PORT={port}", f"TCP_PORT={tcp_port}"),
             "run-system-command", timeout, check)
    print("arm64 VirtIO block to UDP DMA slice, rollback, padding and queue reuse: PASS", flush=True)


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
            *compiler, "--target=" + os.environ.get("MUSL_TARGET", "aarch64-unknown-musl"),
                "-isystem", str(sysroot / "include"), "-mcpu=cortex-a53", f"--sysroot={sysroot}",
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
        "--base", str(directory / "system.img"), "--compat-elf", "musl-probe", str(elf),
        "--compat-elf", "musl-legacy", str(legacy),
        "--compat-elf", "musl-terminal", str(terminal), "--compat-elf", "musl-links", str(links),
        "--compat-elf", "musl-pty", str(pty),
        "--compat-elf", "musl-capacity", str(scale),
        "--compat-elf", "musl-schedule", str(schedule),
        "--compat-elf", "futex-queues", str(futex),
        "--compat-elf", "musl-fork-memory", str(fork_memory),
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
    probes = ("checks", "fault", "code", "guard", "spin", "wait", "threads", "fork")
    if arch == "riscv64":
        probes += ("privileged",)
        incompatible = directory / "hard-float.elf"
        content = bytearray((directory / "user" / "hello.elf").read_bytes())
        content[48] |= 4
        incompatible.write_bytes(content)
        items.extend(("--elf", "hard-float", str(incompatible)))
    if arch not in ("mips", "mipsel"):
        probes += ("noexec",)
    if arch in ("armv7", "armv7-thumb", "x86", "x64", "mips", "mipsel", "riscv64"):
        probes += ("parallel", "compute", "remote", "migrate")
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
        if "privileged" in probes:
            console.command(b"run hard-float", b"user: invalid ELF\r\n")
            console.command(b"run privileged", b"user: status 132\r\n")
            console.command(b"mem", b"free pages 16/16\r\n")
            print("riscv64 LP64D rejected, U-mode privileged instruction SIGILL and reuse: PASS",
                  flush=True)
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
        samples = []
        for _ in range(5):
            start = time.monotonic_ns()
            console.command(b"run threads", b"user: status 0\r\n")
            samples.append(time.monotonic_ns() - start)
        print(f"{arch} foreground preemption and join ns {samples}", flush=True)
        console.command(b"mem", b"free pages 16/16\r\n")
        samples = []
        for _ in range(5):
            start = time.monotonic_ns()
            console.command(b"run fork", b"user: status 0\r\n")
            samples.append(time.monotonic_ns() - start)
        print(f"{arch} foreground fork and wait ns {samples}", flush=True)
        console.command(b"mem", b"free pages 16/16\r\n")
        for name, status in ((b"fault", 139), (b"code", 139), (b"guard", 139), (b"spin", 124)):
            console.command(b"run " + name, f"user: status {status}\r\n".encode())
        if "noexec" in probes:
            console.command(b"run noexec", b"user: status 139\r\n")
        console.command(b"run checks", b"foreground: data, zero fill and syscall validation OK\r\n"
                                        b"user: status 0\r\n")
        start = time.monotonic_ns()
        console.send(b"run wait\r")
        console.expect(b"run wait\r\nwaiting\r\n")
        elapsed = time.monotonic_ns() - start
        if elapsed < 70_000_000:
            raise AssertionError(f"{arch} foreground poll returned early {elapsed} ns")
        time.sleep(0.01)
        wake = time.monotonic_ns()
        console.send(b"A")
        console.expect(b"reading\r\n")
        latency = time.monotonic_ns() - wake
        time.sleep(0.01)
        console.send(b"B")
        console.expect(b"child parked\r\n")
        console.send(b"C")
        console.expect(b"user: status 124\r\n" + PROMPT)
        print(f"{arch} foreground timers {elapsed} ns, serial response {latency} ns", flush=True)
        console.command(b"sleep 15", b"slept\r\n")

    custom = (*settings, f"SYSTEM_IMAGE={image}")
    make(*custom, "all")
    boot(custom, "run-command", timeout, check)

    if arch in ("armv7", "armv7-thumb", "x86", "x64", "mips", "mipsel", "riscv64"):
        for cores in (1, 2, 4, 8):
            def parallel(console):
                console.expect(f"MiniOS {arch}\r\n".encode() + PROMPT)
                expected = f"{cores}\r\nuser: status 0\r\n".encode()
                for program in ("parallel", "compute"):
                    samples = []
                    for _ in range(5):
                        start = time.monotonic_ns()
                        console.command(f"run {program}".encode(), expected)
                        samples.append(time.monotonic_ns() - start)
                    print(f"{arch} SMP={cores} {program} ns {samples}", flush=True)
                console.command(b"mem", b"free pages 16/16\r\n")
                if cores > 1:
                    slices = []
                    for _ in range(20):
                        start = time.monotonic_ns()
                        console.command(b"run migrate", b"user: status 0\r\n")
                        slices.append(time.monotonic_ns() - start)
                        console.command(b"run parallel", expected)
                        console.command(b"run compute", expected)
                        console.command(b"run threads", b"user: status 0\r\n")
                        console.command(b"run remote", b"user: status 139\r\n")
                        console.command(b"run fork", b"user: status 0\r\n")
                        console.command(b"mem", b"free pages 16/16\r\n")
                    print(f"{arch} SMP={cores} migrate ns {slices}", flush=True)
                    print(f"{arch} SMP={cores} 20 fault and reuse cycles: PASS", flush=True)

            boot((*custom, f"SMP={cores}"), "run-command", timeout, parallel)

    if arch in ("x86", "x64", "riscv64"):
        # Exercise non-power-of-two CPU sets and the alternate 32-bit PC page directory.
        for cores in ((3, 5, 6, 7, 2) if arch == "x86" else (3, 5, 6, 7)):

            def topology(console):
                console.expect(f"MiniOS {arch}\r\n".encode() + PROMPT)
                for _ in range(3):
                    console.command(b"run migrate", b"user: status 0\r\n")
                    console.command(b"run compute", f"{cores}\r\nuser: status 0\r\n".encode())
                    console.command(b"run remote", b"user: status 139\r\n")
                    console.command(b"run fork", b"user: status 0\r\n")
                    console.command(b"mem", b"free pages 16/16\r\n")

            options = (*custom, f"SMP={cores}")
            if cores == 2:
                options += ("emulator=qemu-system-i386 -machine pc -cpu qemu32,-pae,-nx",)
            boot(options, "run-command", timeout, topology)
            mode = "hart routing" if arch == "riscv64" else "APIC routing"
            print(f"{arch} SMP={cores} {'basic paging' if cores == 2 else mode}: PASS", flush=True)

    if arch == "riscv64":
        # Four harts boot, but only the three described by firmware may execute user work.
        tree = directory / "three-harts.dtb"
        launch = shlex.split(make(*custom, "SMP=3", "run-command", capture=True))
        subprocess.run([*launch, "-machine", f"dumpdtb={tree}"], cwd=MINIOS, check=True,
                       timeout=timeout, stderr=subprocess.PIPE)

        def limited(console):
            console.expect(b"MiniOS riscv64\r\n" + PROMPT)
            console.command(b"run compute", b"3\r\nuser: status 0\r\n")
            console.command(b"mem", b"free pages 16/16\r\n")

        boot((*custom, "SMP=4"), "run-command", timeout, limited, ("-dtb", str(tree)))
        print("riscv64 SMP=4 firmware limits dispatch to three harts: PASS", flush=True)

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
    print(f"{arch} native ELF, fork, preemption, join, VFS, poll, sparse descriptors, protected memory, watchdog and image CRC: PASS", flush=True)


def check_cpu_layout(arch, build):
    """Check the final linker's placement of independently writable scheduler records."""
    if arch == "armv6":
        return
    if arch == "arm64":
        expected = {"g_idle": (64, 64), "g_hints": (64, 64),
                    "g_completed": (64, 4), "g_collecting": (64, 4)}
    else:
        expected = {"g_workers": (64, 7 * 64)}
        if arch in ("x86", "x64"):
            expected.update(g_stacks=(512, 7 * 1536), g_tables=(64, 7 * 192))
        if arch in ("armv7", "armv7-thumb"):
            expected["g_stacks"] = (64, 7 * 1024)
        if arch == "riscv64":
            expected.update(MiniOSRiscvStacks=(64, 7 * 4096), g_sv39_root=(4096, 4096),
                            g_sv39_middle=(4096, 4096), g_sv39_leaves=(4096, 4096))
    elf = Path(build) / arch / "minios.elf"
    listing = subprocess.check_output(
        [os.getenv("LLVM_NM", "llvm-nm"), "--format=posix", "--defined-only", elf], text=True)
    occupied = set()
    for name, (alignment, size) in expected.items():
        rows = [line.split() for line in listing.splitlines()
                if line.partition(" ")[0] == name or
                line.partition(" ")[0].endswith(f"{len(name)}{name}E")]
        if len(rows) != 1:
            raise RuntimeError(f"{arch} expected one {name}, got {rows}")
        address, length = (int(value, 16) for value in rows[0][2:4])
        lines = set(range(address // 64, (address + length + 63) // 64))
        if address % alignment or length != size or lines & occupied:
            raise RuntimeError(f"{arch} unexpected scheduler placement for {name}: {rows}")
        occupied.update(lines)
        print(f"{arch} layout {name} address={address:#x} bytes={length} PASS", flush=True)


def smoke(arch, build, timeout, network, musl_sysroot, desktop, micropython_elf, uefi, scan_cpus=129):
    """Build one target and exercise its available kernel and user interfaces."""
    settings = (f"ARCH={arch}", f"BUILD={build}")
    make(*settings, "all")
    check_cpu_layout(arch, build)
    boot((*settings, "SMP=1"), "run-command", timeout, lambda console: check_console(console, arch, build))
    if arch in ("x86", "x64"):
        check_hotplug(boot, settings, arch, timeout)
    if arch != "arm64":
        check_foreground(settings, timeout, build, arch)
    if arch == "arm64":
        check_device_binding(settings, timeout, build)
        pty_program = check_external_image(settings, timeout, build, scan_cpus)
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
            check_ipv6(settings, timeout, build, boot, expect_arm64_boot, PROMPT)
            check_dhcp_timers(build)
            check_tcp_stream(build)
            network_settings = (*settings, f"DISK={Path(build) / 'smoke-data.raw'}")
            if uefi:
                make(*network_settings, "uefi-image")
            check_file_dma(settings, timeout, build)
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
    parser.add_argument("--smp-scan", type=int, default=129, metavar="N",
                        help="number of AArch64 vCPUs to check for user execution (default 129)")
    parser.add_argument("--desktop", action="store_true", help="verify ARM64 desktop through QMP")
    parser.add_argument("--uefi", action="store_true", help="verify ARM64 EDK2 firmware boot")
    parser.add_argument("--network", action="store_true", help="verify ARM64 DHCP, DNS, UDP and TCP using localhost fixtures")
    parser.add_argument("--musl-sysroot", type=Path, help="run a static AArch64 musl libc program")
    parser.add_argument("--micropython-elf", type=Path, help="verify a static MicroPython Unix ELF")
    options = parser.parse_args()
    subprocess.run([sys.executable, str(Path(__file__).with_name("progress.py"))], check=True)
    if options.smp_scan < 2:
        parser.error("--smp-scan requires at least two CPUs")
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
        check_patterns(build)
        check_formats(build)
        check_input(build)
        check_characters(build)
        check_memory_streams(build)
        check_thread_storage(build)
        check_object_pool(build)
        check_writeback(build)
        check_volume(build)
        check_scheduler_queues(build)
        check_driver_bus(build)
    for arch in options.arch or arches:
        with tempfile.TemporaryDirectory(prefix=f"minios-smoke-{arch}-") as build:
            try:
                smoke(arch, build, options.timeout, options.network, options.musl_sysroot,
                      options.desktop, options.micropython_elf, options.uefi, options.smp_scan)
            except (OSError, RuntimeError, subprocess.CalledProcessError) as error:
                print(f"{arch}: FAIL\n{error}", flush=True)
                success = False
            else:
                print(f"{arch}: PASS", flush=True)
    return 0 if success else 1


if __name__ == "__main__":
    raise SystemExit(main())
