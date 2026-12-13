"""Exercise original filesystem code against independently formatted disposable images."""

import argparse
import mmap
from pathlib import Path
import shlex
import shutil
import sys
import subprocess
import tempfile
import threading
import time

from smoke import MINIOS, PROMPT, Console, make

sys.path.insert(0, str(MINIOS / "tools"))
import media_port


def exfat(disk, create):
    """Use an independent implementation for formatting and whole-file readback."""
    from FATtools import disk as image
    from FATtools.Volume import vopen, vclose
    from FATtools.mkfat import exfat_mkfs

    if sys.platform == "darwin":
        # The tool normally asks a physical device for its size. Fixtures are plain files.
        image.get_size = lambda path: Path(path).stat().st_size
    if create:
        volume = vopen(str(disk), "r+b", what="disk")
        exfat_mkfs(volume, volume.size)
        vclose(volume)
    root = vopen(str(disk), "r+b" if create else "rb")
    try:
        if create:
            folder = root.mkdir("docs")
            file = folder.create("volume-test.bin")
            file.write(b"a" * 4096)
            if disk.stem == "exfat-chain":
                file.close()
                gap = folder.create("space.bin")
                gap.write(b"x" * 4096)
                gap.close()
                file = folder.open("volume-test.bin")
                file.seek(4096)
            file.write(b"a" * 4096)
            file.close()
        else:
            file = root.opendir("docs").open("volume-test.bin")
            if bool(file.Entry.IsContig()) != (disk.stem == "exfat"):
                raise AssertionError("unexpected exFAT allocation mode")
            return file.read()
    finally:
        vclose(root)


def volume(directory, kind):
    """Populate a nested multi-block file without using any MiniOS serialization."""
    disk = directory / f"{kind}.raw"
    payload = directory / "volume-test.bin"
    payload.write_bytes(b"a" * (286720 if kind == "ext2" else 8192))
    with disk.open("wb") as stream:
        stream.truncate(64 << 20)
    if kind.startswith("exfat"):
        exfat(disk, True)
    elif kind == "fat32":
        subprocess.run(["mformat", "-i", disk, "-F", "::"], check=True)
        subprocess.run(["mmd", "-i", disk, "::/docs"], check=True)
        subprocess.run(["mcopy", "-i", disk, payload, "::/docs/"], check=True)
    else:
        subprocess.run(["mke2fs", "-q", "-t", kind, "-b", "1024", "-F", disk], check=True)
        for request in ("mkdir /docs", "write volume-test.bin /docs/volume-test.bin"):
            subprocess.run(["debugfs", "-w", "-R", request, disk], cwd=directory, check=True)
    return disk


def verify(directory, disk, kind):
    """Independently check all bytes and the allocation metadata after stopping the machine."""
    output = directory / "returned.bin"
    if kind.startswith("exfat"):
        output.write_bytes(exfat(disk, False))
    elif kind == "fat32":
        subprocess.run(["mcopy", "-i", disk, "::/docs/volume-test.bin", output], check=True)
        checker = shutil.which("fsck_msdos") or "fsck.fat"
        subprocess.run([checker, "-n", disk], check=True)
    else:
        subprocess.run(["debugfs", "-R", "dump /docs/volume-test.bin returned.bin", disk],
                       cwd=directory, check=True)
        subprocess.run(["e2fsck", "-fn", disk], check=True)
    expected = bytearray((directory / "volume-test.bin").read_bytes())
    expected[4094:4098] = b"done"
    if kind == "ext2":
        expected[275454:275458] = b"done"
    if output.read_bytes() != expected:
        raise AssertionError("wrong externally read payload")


def run(settings, arch, kernel, disk, directory, *, program=None):
    """Boot a full guest with a VirtIO disk or a foreground shared-memory sector link."""
    arm = arch == "arm64"
    action = "run-disk-command" if arm and disk else "run-command"
    command = shlex.split(make(*settings, *([f"DISK={disk}"] if disk else []), action, capture=True))
    ram = directory / "ram"
    with ram.open("w+b") as stream:
        stream.truncate(8 << 20)
        memory = mmap.mmap(stream.fileno(), 0)
    if not arm and disk:
        offset = media_port.attach(command, kernel, ram)
    stop = threading.Event()
    worker = None
    if program is None:
        program = b"media-file" if disk else b"tmp-volume"
    samples = []
    with memory, subprocess.Popen(command, cwd=MINIOS, stdin=subprocess.PIPE,
                                  stdout=subprocess.PIPE) as process:
        try:
            console = Console(process, 15)
            console.expect(f"MiniOS {arch}\r\n".encode() + PROMPT)
            if not arm and disk:
                worker = media_port.start(memory, offset, disk, stop)
            for _ in range(5):
                if arm:
                    console.send(b"sh\r")
                    console.expect(b"sh\r\nsh$ ")
                start = time.monotonic_ns()
                if arm:
                    console.send(b"exec " + program + b"\r")
                    console.expect(b"exec " + program + b"\r\n")
                    result = console.line()
                    if not result.startswith(b"posix: status 0,"):
                        raise AssertionError(result)
                    console.expect(PROMPT)
                else:
                    console.command(b"run " + program, b"user: status 0\r\n")
                samples.append(time.monotonic_ns() - start)
        finally:
            stop.set()
            if worker:
                worker.join()
            process.terminate()
            process.wait(timeout=5)
    return samples


def check(build, arch):
    """Build and boot the same test program on every architecture."""
    folder = build / arch
    settings = (f"ARCH={arch}", f"BUILD={build}", "SMP=1", "MEMORY=8M")
    enabled = set(make(*settings, "list-modules", capture=True).split())
    if not enabled.intersection({"ext2", "ext4", "exfat", "fat32", "tmpfs"}):
        raise ValueError("enable at least one filesystem to run media-check")
    if arch == "arm64":
        if "shell" not in enabled:
            raise ValueError("arm64 media-check requires the shell to start test programs")
        if "python" in enabled:
            settings += ("MEMORY=64M",)
    make(*settings, "all", "media-probe")
    extra = ["--elf", "tmp-volume", folder / "tmp-volume.elf"] if "tmpfs" in enabled else []
    image = folder / "media.img"
    capacity = ["--capacity", "0x600000"] if arch == "arm64" and "python" in enabled else []
    subprocess.run([sys.executable, MINIOS / "tools/pack-system.py", image, *capacity, "--base",
                    folder / "system.img", "--elf", "media-file", folder / "media-file.elf", *extra],
                   check=True)
    settings = (*settings, f"SYSTEM_IMAGE={image}")
    make(*settings, "all")
    for kind in ("tmpfs", "ext2", "exfat", "exfat-chain", "ext4", "fat32"):
        if kind.split("-")[0] not in enabled:
            continue
        with tempfile.TemporaryDirectory(prefix="minios-disk-") as scratch:
            directory = Path(scratch).resolve()
            disk = None if kind == "tmpfs" else volume(directory, kind)
            samples = run(settings, arch, folder / "minios.elf", disk, directory)
            if disk:
                verify(directory, disk, kind)
            print(f"{arch} {kind} PASS ns {samples}", flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("arches", nargs="*")
    parser.add_argument("--build", type=Path)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="minios-media-") as root:
        for target in args.arches or make("list-archs", capture=True).split():
            check((args.build or Path(root)).resolve(), target)
