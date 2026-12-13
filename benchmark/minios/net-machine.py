"""Exercise a complete AArch64 machine with two independent raw Ethernet peers."""

import os
from pathlib import Path
import shlex
import socket
import subprocess
import sys
import tempfile

from smoke import Console, MINIOS, expect_arm64_boot, make


def exercise(build, peer, cores):
    """Attach one packet socket per queue pair, with no forwarding between peers."""
    settings = ("ARCH=arm64", f"BUILD={build}", "MEMORY=8M", f"SMP={cores}")
    command = shlex.split(make(*settings, "run-net-command", capture=True))
    command[0] = os.environ.get("MQ_EMULATOR", command[0])
    start = command.index("virtio-net-device,netdev=net0")
    with tempfile.TemporaryFile() as log:
        left, right = socket.socketpair(type=socket.SOCK_DGRAM)
        top, bottom = socket.socketpair(type=socket.SOCK_DGRAM)
        with left, right, top, bottom:
            fds = (left.fileno(), top.fileno())
            command[start] += ",mq=on,mac=52:54:00:12:34:56"
            command[start + 2] = f"tap,id=net0,fds={fds[0]}:{fds[1]}"
            process = subprocess.Popen(command, cwd=MINIOS, pass_fds=fds, stdin=subprocess.PIPE,
                                       stdout=subprocess.PIPE, stderr=log)
            try:
                expect_arm64_boot(Console(process, 12), False)
                endpoints = (right.fileno(), bottom.fileno())
                print(f"arm64 SMP={cores} 8 MiB", flush=True)
                for _ in range(5):
                    subprocess.run([str(peer), *map(str, endpoints)], pass_fds=endpoints,
                                   check=True, timeout=40)
            finally:
                process.terminate()
                try:
                    process.communicate(timeout=3)
                except subprocess.TimeoutExpired:
                    process.kill()
                    process.communicate()
                log.seek(0)
                if output := log.read():
                    print(output.decode(errors="replace"))


def main():
    """Build the unmodified system and exercise single- and multi-CPU boots."""
    if sys.platform == "darwin" and not os.environ.get("MQ_EMULATOR"):
        raise SystemExit("Set MQ_EMULATOR to a datagram-capable QEMU as described in net-machine.md")

    with tempfile.TemporaryDirectory(prefix="minios-net-machine-") as build:
        peer = Path(build) / "net-machine"
        subprocess.run([*shlex.split(os.environ.get("HOST_CXX", "c++")), "-std=c++20", "-O2",
                        "-pthread", str(Path(__file__).with_suffix(".cc")), "-o", str(peer)],
                       check=True)
        make("ARCH=arm64", f"BUILD={build}", "all")
        for cores in (1, 4):
            exercise(build, peer, cores)


if __name__ == "__main__":
    main()
