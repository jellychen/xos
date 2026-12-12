#!/usr/bin/env python3
"""Pack the MiniOS read-only /bin volume independently of the kernel."""

import argparse
from pathlib import Path
import struct
import tempfile
import zlib


MAGIC = b"MINIOSR1"
HEADER = struct.Struct("<8sIIII")
ENTRY = struct.Struct("<32sIIII")
MAX_FILES = 128
EXECUTABLE = 1
COMPAT_ABI = 2

# Stable Abi::Program values used by the built-in diagnostic multicall ELF.
DIAGNOSTICS = (
    "check", "child", "fault", "udp-echo", "disk-save", "disk-update",
    "disk-read", "tcp-echo", "tcp-connect",
)
EXTERNAL = len(DIAGNOSTICS)


def unpack_base(source, capacity):
    """Read an existing bounded image and preserve its entry order and startup selectors."""
    with source.open("rb") as stream:
        data = stream.read(capacity + 1)
    if len(data) < HEADER.size or len(data) > capacity:
        raise ValueError("invalid base image size")
    magic, crc, size, count, reserved = HEADER.unpack_from(data)
    data_start = HEADER.size + count * ENTRY.size
    if (magic != MAGIC or size != len(data) or count > MAX_FILES or reserved != 0
            or data_start > size or zlib.crc32(data[12:]) != crc):
        raise ValueError("invalid base image header or checksum")

    entries = []
    for index in range(count):
        name, offset, length, launch, flags = ENTRY.unpack_from(
            data, HEADER.size + index * ENTRY.size
        )
        terminator = name.find(b"\0")
        if (terminator <= 0 or offset < data_start or offset > size or length > size - offset
                or launch > EXTERNAL or flags & ~(EXECUTABLE | COMPAT_ABI)
                or (flags & COMPAT_ABI and (not flags & EXECUTABLE or launch != EXTERNAL))):
            raise ValueError(f"invalid base image entry {index}")
        entries.append((name[:terminator].decode("utf-8"),
                        data[offset:offset + length], launch, flags))
    return entries


def pack(output, entries, capacity):
    """Validate the directory and write a deterministic checksummed byte stream."""
    if len(entries) > MAX_FILES:
        raise ValueError(f"at most {MAX_FILES} directory entries are supported")

    data_start = HEADER.size + len(entries) * ENTRY.size
    payload = bytearray()
    directory = bytearray()
    names = set()
    extents = {}
    for name, source, launch, flags in entries:
        encoded = name.encode("utf-8")
        if not encoded or len(encoded) >= 32 or name in (".", "..") or "/" in name or "\0" in name:
            raise ValueError(f"invalid basename {name!r}")
        if name in names:
            raise ValueError(f"duplicate basename {name!r}")
        names.add(name)

        key = source if isinstance(source, bytes) else Path(source).resolve()
        extent = extents.get(key)
        if extent is None:
            available = capacity - data_start - len(payload)
            length = len(key) if isinstance(key, bytes) else key.stat().st_size
            if available < 0 or length > available:
                raise ValueError(f"{name!r} exceeds the {capacity}-byte boot reservation")
            if isinstance(key, bytes):
                data = key
            else:
                with key.open("rb") as stream:
                    data = stream.read(available + 1)
            if len(data) > available:
                raise ValueError(f"{name!r} exceeds the {capacity}-byte boot reservation")
            extent = (data_start + len(payload), len(data))
            extents[key] = extent
            payload.extend(data)
        directory.extend(ENTRY.pack(encoded, *extent, launch, flags))

    size = data_start + len(payload)
    if size > capacity:
        raise ValueError(f"system image exceeds the {capacity}-byte boot reservation")
    body = struct.pack("<III", size, len(entries), 0) + directory + payload
    output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.NamedTemporaryFile(dir=output.parent, delete=False) as stream:
        temporary = Path(stream.name)
        try:
            stream.write(struct.pack("<8sI", MAGIC, zlib.crc32(body)))
            stream.write(body)
            stream.close()
            temporary.replace(output)
        finally:
            temporary.unlink(missing_ok=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    parser.add_argument("--capacity", type=lambda number: int(number, 0), default=0x200000)
    parser.add_argument("--base", type=Path, help="include entries from an existing image")
    parser.add_argument("--elf", nargs=2, metavar=("NAME", "PATH"), action="append", default=[])
    parser.add_argument("--compat-elf", nargs=2, metavar=("NAME", "PATH"), action="append",
                        default=[], help="use the AArch64 compatibility process-entry and syscall ABI")
    parser.add_argument("--file", nargs=2, metavar=("NAME", "PATH"), action="append", default=[])
    parser.add_argument("--diagnostics", type=Path, help="include aliases for the built-in checks")
    options = parser.parse_args()

    entries = [(name, path, EXTERNAL, EXECUTABLE) for name, path in options.elf]
    entries.extend((name, path, EXTERNAL, EXECUTABLE | COMPAT_ABI)
                   for name, path in options.compat_elf)
    entries.extend((name, path, EXTERNAL, 0) for name, path in options.file)
    if options.diagnostics:
        entries.extend((name, options.diagnostics, code, EXECUTABLE)
                       for code, name in enumerate(DIAGNOSTICS))
    if options.capacity < HEADER.size:
        parser.error("--capacity must fit an image header")
    try:
        if options.base:
            entries = unpack_base(options.base, options.capacity) + entries
        pack(options.output, entries, options.capacity)
    except (OSError, ValueError) as error:
        parser.exit(1, f"pack-system: {error}\n")


if __name__ == "__main__":
    main()
