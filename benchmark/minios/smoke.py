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
import sys
import tempfile
import time


MINIOS = Path(__file__).resolve().parents[2] / "components" / "minios"
PROMPT = b"mini> "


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


def check_console(console, arch, build):
    """Check boot, repeated IRQ wakes, line handling, storage bounds and page reuse."""
    console.expect(f"MiniOS {arch}\r\n".encode() + PROMPT)
    console.command(b"info", f"arch {arch}\r\n".encode())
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
    command(b"ls /", b"bin\r\nshell-file\r\n")
    command(b"ls /bin | wc -c", b"115\r\n")
    command(b"env", b"PATH=/bin\r\nHOME=/\r\n")
    command(b"echo blocked > /bin/new", b"sh: echo (errno 30)\r\n")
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


def boot(settings, run_target, timeout, check):
    """Run a guest check against one QEMU invocation and always clean it up."""
    launch = shlex.split(make(*settings, run_target, capture=True))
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

    program = link_elf("external", compile_c("external"))
    simd = directory / "fpsimd-test.o"
    subprocess.run([
        *compiler, *target, "-c", str(Path(__file__).with_name("fpsimd-test.S")), "-o", str(simd),
    ], check=True)
    runtime = link_elf("runtime", compile_c("runtime"),
                       compile_c("signal-check", "-DMINIOS_NATIVE_POSIX"), simd)
    terminal = link_elf("terminal", compile_c("terminal-check", "-DMINIOS_NATIVE_POSIX"))

    asset = directory / "external-data"
    asset.write_bytes(b"first-page".ljust(4096, b"\x00") + b"second-page\n")
    image = directory / "expanded.img"
    subprocess.run([
        sys.executable, str(MINIOS / "tools" / "pack-system.py"), str(image),
        "--base", str(directory / "system.img"),
        "--elf", "external", str(program), "--elf", "runtime", str(runtime),
        "--elf", "terminal", str(terminal),
        "--file", "external-data", str(asset),
    ], check=True)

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
    print("arm64 external ELF, memory, FP/SIMD, sockets and terminal job control: PASS", flush=True)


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


def check_network(settings, timeout, build):
    """Verify UDP, outbound TCP and inbound TCP using real VirtIO frames."""

    def reserve_port(kind):
        with socket.socket(socket.AF_INET, kind) as reservation:
            reservation.bind(("127.0.0.1", 0))
            return reservation.getsockname()[1]

    udp_port = reserve_port(socket.SOCK_DGRAM)
    tcp_port = reserve_port(socket.SOCK_STREAM)
    disk = Path(build) / "smoke-data.raw"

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
            console.expect(b"MiniOS arm64\r\n" + PROMPT)

            # Open from the guest before any input on the Ethernet interface primes its ARP cache.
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

        boot((*settings, f"UDP_PORT={udp_port}", f"TCP_PORT={tcp_port}", f"DISK={disk}"),
             "run-system-command", timeout, check)
    print("arm64 VirtIO UDP and TCP active/passive stream tests: PASS", flush=True)


def check_musl_image(settings, timeout, build, sysroot):
    """Link an unmodified static musl executable and run it on the same stock kernel."""
    directory = Path(build) / "arm64"
    compiler = shlex.split(os.environ.get("CLANG", os.environ.get("CLANGXX", "clang")))
    linker = shlex.split(os.environ.get("LD_LLD", "ld.lld"))
    library = sysroot / "lib"
    sources = ("musl-probe", "signal-check", "terminal-check")
    objects = []
    elf = directory / "musl-probe.elf"
    legacy = directory / "musl-legacy.elf"
    terminal = directory / "musl-terminal.elf"
    image = directory / "musl-system.img"
    for name in sources:
        source = Path(__file__).with_name(name + ".c")
        obj = directory / (name + "-musl.o")
        subprocess.run([
            *compiler, "--target=aarch64-linux-musl", "-mcpu=cortex-a53", f"--sysroot={sysroot}",
            "-x", "c", "-std=c17", "-D_POSIX_C_SOURCE=200809L", "-D_XOPEN_SOURCE=700",
            "-O2", "-Wall", "-Wextra", "-Werror", "-fno-pic", "-fno-pie",
            "-c", str(source), "-o", str(obj),
        ], check=True)
        objects.append(str(obj))
    for target, layout, inputs in ((elf, [], objects[:2]),
                                   (legacy, ["--image-base=0xc0000000"], objects[:2]),
                                   (terminal, [], objects[2:])):
        subprocess.run([
            *linker, "-static", "--gc-sections", "--strip-debug", "--build-id=none", *layout,
            str(library / "crt1.o"), str(library / "crti.o"), *inputs, str(library / "libc.a"),
            str(library / "crtn.o"), "-o", str(target),
        ], check=True)
    subprocess.run([
        sys.executable, str(MINIOS / "tools" / "pack-system.py"), str(image),
        "--base", str(directory / "system.img"), "--linux-elf", "musl-probe", str(elf),
        "--linux-elf", "musl-legacy", str(legacy),
        "--linux-elf", "musl-terminal", str(terminal),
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
    boot((*custom, "RNG="), "run-command", timeout, check_without_entropy)
    make(*custom, "size-check")
    print("arm64 unmodified musl: normal and legacy ELF, POSIX probes and terminal job control: PASS", flush=True)


def smoke(arch, build, timeout, network, musl_sysroot):
    """Build one target and exercise its available kernel and user interfaces."""
    settings = (f"ARCH={arch}", f"BUILD={build}")
    make(*settings, "all")
    boot(settings, "run-command", timeout, lambda console: check_console(console, arch, build))
    if arch == "arm64":
        check_external_image(settings, timeout, build)
        check_disk(settings, timeout, build)
        if musl_sysroot is not None:
            check_musl_image(settings, timeout, build, musl_sysroot)
        if network:
            check_network(settings, timeout, build)


def shutdown(signum, _frame):
    """Unwind active process and build cleanup on SIGTERM."""
    raise SystemExit(128 + signum)


def main():
    signal.signal(signal.SIGTERM, shutdown)
    arches = make("list-archs", capture=True).split()
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("arch", nargs="*", metavar="ARCH", help=", ".join(arches))
    parser.add_argument("--timeout", type=float, default=5, help="seconds for each serial response")
    parser.add_argument("--network", action="store_true", help="verify ARM64 NIC via localhost UDP and TCP")
    parser.add_argument("--musl-sysroot", type=Path, help="run a static AArch64 musl libc program")
    options = parser.parse_args()
    if options.timeout <= 0:
        parser.error("--timeout must be positive")
    for arch in options.arch:
        if arch not in arches:
            parser.error(f"unknown architecture {arch!r}")

    if options.network and options.arch and "arm64" not in options.arch:
        parser.error("--network requires the arm64 target")

    if options.musl_sysroot is not None:
        if options.arch and "arm64" not in options.arch:
            parser.error("--musl-sysroot requires the arm64 target")
        options.musl_sysroot = options.musl_sysroot.resolve()
        for name in ("lib/crt1.o", "lib/crti.o", "lib/crtn.o", "lib/libc.a", "include/stdio.h"):
            if not (options.musl_sysroot / name).is_file():
                parser.error(f"{options.musl_sysroot} is missing {name}")

    success = True
    with tempfile.TemporaryDirectory(prefix="minios-smoke-") as build:
        for arch in options.arch or arches:
            try:
                smoke(arch, build, options.timeout, options.network, options.musl_sysroot)
            except (OSError, RuntimeError, subprocess.CalledProcessError) as error:
                print(f"{arch}: FAIL\n{error}", flush=True)
                success = False
            else:
                print(f"{arch}: PASS", flush=True)
    return 0 if success else 1


if __name__ == "__main__":
    raise SystemExit(main())
