"""Attach an explicitly selected raw image to a foreground QEMU machine."""

import argparse
import mmap
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import threading


def service(memory, offset, disk, stop, ready):
    """Serve only validated 512-byte offsets within the selected disk image."""
    with disk.open("r+b", buffering=0) as stream:
        count = disk.stat().st_size // 512
        struct.pack_into("<I", memory, offset + 4, count)
        ready.set()
        while not stop.is_set():
            op = memory[offset]
            if not op:
                stop.wait(0.00005)
                continue
            sector = struct.unpack_from("<I", memory, offset + 8)[0]
            if sector >= count or op not in (1, 2, 3):
                memory[offset] = 255
                return
            stream.seek(sector * 512)
            if op == 1:
                memory[offset + 16:offset + 528] = stream.read(512)
            elif op == 2:
                if stream.write(memory[offset + 16:offset + 528]) != 512:
                    memory[offset] = 255
                    return
            else:
                os.fsync(stream.fileno())
            memory[offset] = 0


def attach(command, kernel, ram):
    """Locate the linked mailbox and append the matching QEMU RAM backend."""
    symbols = subprocess.check_output([os.getenv("LLVM_NM", "llvm-nm"), kernel], text=True)
    address = next((line.split()[0] for line in symbols.splitlines()
                    if line.endswith(" MiniOSMediaPort")), None)
    if address is None:
        raise ValueError("enable filesystem and a media format for this target")
    offset = int(address, 16) & 0x1fffffff
    if offset + 528 > 8 << 20:
        raise ValueError("media port is outside guest RAM")
    if "," in str(ram):
        raise ValueError("QEMU RAM path must not contain commas")
    command += ["-object", f"memory-backend-file,id=ram,size=8M,share=on,mem-path={ram}",
                "-machine", "memory-backend=ram"]
    return offset


def start(memory, offset, disk, stop):
    """Publish geometry only after boot clears the kernel BSS."""
    length = disk.stat().st_size
    if not disk.is_file() or length % 512 or not 0 < length // 512 <= 0xffffffff:
        raise ValueError("expected a sector-aligned raw disk image below 2 TiB")
    ready = threading.Event()
    worker = threading.Thread(target=service, args=(memory, offset, disk, stop, ready), daemon=True)
    worker.start()
    if not ready.wait(3):
        stop.set()
        raise RuntimeError("cannot open media image")
    return worker


def main():
    """Forward the console while servicing an eight-MiB foreground machine."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("kernel", type=Path)
    parser.add_argument("disk", type=Path)
    parser.add_argument("command", nargs=argparse.REMAINDER)
    args = parser.parse_args()
    stop = threading.Event()
    with tempfile.TemporaryDirectory(prefix="minios-ram-") as directory:
        ram = Path(directory) / "ram"
        offset = attach(args.command, args.kernel, ram)
        with ram.open("w+b") as stream:
            stream.truncate(8 << 20)
            memory = mmap.mmap(stream.fileno(), 0)
        with memory, subprocess.Popen(args.command, stdout=subprocess.PIPE) as process:
            worker = None
            try:
                banner = process.stdout.readline()
                if not banner.startswith(b"MiniOS "):
                    raise RuntimeError(f"missing MiniOS boot banner: {banner!r}")
                worker = start(memory, offset, args.disk, stop)
                sys.stdout.buffer.write(banner)
                sys.stdout.buffer.flush()
                while data := process.stdout.read1(4096):
                    sys.stdout.buffer.write(data)
                    sys.stdout.buffer.flush()
                return process.wait()
            finally:
                stop.set()
                if worker:
                    worker.join()
                if process.poll() is None:
                    process.terminate()


if __name__ == "__main__":
    sys.exit(main())
