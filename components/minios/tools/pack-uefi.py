#!/usr/bin/env python3
"""Pack a small GPT/FAT16 disk with the Arm64 removable-media EFI entry."""

import argparse
from dataclasses import dataclass
import hashlib
import os
from pathlib import Path
import struct
import tempfile
import uuid
import zlib


SECTOR = 512
PARTITION_LBA = 2048
GPT_ENTRIES = 128
GPT_ENTRY_BYTES = 128
GPT_TABLE_SECTORS = GPT_ENTRIES * GPT_ENTRY_BYTES // SECTOR
ROOT_ENTRIES = 64
ROOT_SECTORS = ROOT_ENTRIES * 32 // SECTOR
MIN_FAT16_CLUSTERS = 4085
MAX_FAT16_CLUSTERS = 65524
EFI_SYSTEM_PARTITION = uuid.UUID("c12a7328-f81f-11d2-ba4b-00a0c93ec93b")
SYSTEM_BUDGET = 10_000_000


def sectors(bytes_):
    """Return the number of whole sectors needed for bytes_ bytes."""
    return (bytes_ + SECTOR - 1) // SECTOR


def directory_entry(name, cluster, size=0, is_directory=False):
    """Encode a root or subdirectory short-name entry."""
    if name in (".", ".."):
        short = name.ljust(11)
    else:
        stem, _, extension = name.partition(".")
        if not stem or len(stem) > 8 or len(extension) > 3 or name != name.upper():
            raise ValueError(f"Invalid short file name {name!r}")
        short = stem.ljust(8) + extension.ljust(3)

    entry = bytearray(32)
    entry[:11] = short.encode("ascii")
    entry[11] = 0x10 if is_directory else 0x20
    # Use the first representable FAT date to keep the image reproducible.
    struct.pack_into("<H", entry, 16, 0x0021)
    struct.pack_into("<H", entry, 24, 0x0021)
    struct.pack_into("<HI", entry, 26, cluster, size)
    return entry


@dataclass
class Fat16:
    """One ESP whose allocation table and payload are kept in the output image."""

    image: bytearray
    clusters: int
    fat_sectors: int
    next_cluster: int = 2

    @property
    def data_offset(self):
        return (1 + 2 * self.fat_sectors + ROOT_SECTORS) * SECTOR

    def initialize(self):
        """Write the FAT16 boot sector, volume label and reserved FAT entries."""
        self.image[:11] = b"\xeb\x3c\x90MINIOS  "
        struct.pack_into(
            "<HBHBHHBHHHII", self.image, 11, SECTOR, 1, 1, 2, ROOT_ENTRIES,
            len(self.image) // SECTOR, 0xF8, self.fat_sectors, 63, 255, PARTITION_LBA, 0,
        )
        struct.pack_into("<BBBI11s8s", self.image, 36, 0x80, 0, 0x29, 0x4D494E49,
                         b"MINIOS ESP ", b"FAT16   ")
        self.image[510:512] = b"\x55\xaa"
        struct.pack_into("<HH", self.image, SECTOR, 0xFFF8, 0xFFFF)

    def allocate(self, data):
        """Reserve a contiguous cluster chain and return its starting cluster."""
        count = sectors(len(data))
        first = self.next_cluster
        end = first + count
        if not count or end > self.clusters + 2:
            raise ValueError("EFI System Partition allocation overflow")
        for cluster in range(first, end):
            successor = 0xFFFF if cluster + 1 == end else cluster + 1
            struct.pack_into("<H", self.image, SECTOR + 2 * cluster, successor)
        self.next_cluster = end
        start = self.data_offset + (first - 2) * SECTOR
        self.image[start:start + len(data)] = data
        return first

    def write_root(self, entries):
        """Write the fixed-size FAT16 root and copy the allocation table."""
        start = (1 + 2 * self.fat_sectors) * SECTOR
        self.image[start:start + len(entries)] = entries
        fat_size = self.fat_sectors * SECTOR
        self.image[SECTOR + fat_size:SECTOR + 2 * fat_size] = self.image[SECTOR:SECTOR + fat_size]


def fat_partition(loader, kernel, system):
    """Assemble the ESP contents and the EFI/BOOT fallback path."""
    used = 2 + sum(sectors(len(blob)) for blob in (loader, kernel, system))
    clusters = max(MIN_FAT16_CLUSTERS, used + 32)
    if clusters > MAX_FAT16_CLUSTERS:
        raise ValueError("Payload exceeds the FAT16 cluster limit")
    fat_sectors = sectors(2 * (clusters + 2))
    partition_sectors = 1 + 2 * fat_sectors + ROOT_SECTORS + clusters
    partition = Fat16(bytearray(partition_sectors * SECTOR), clusters, fat_sectors)
    partition.initialize()

    loader_cluster = partition.allocate(loader)
    kernel_cluster = partition.allocate(kernel)
    system_cluster = partition.allocate(system)
    efi_cluster = partition.next_cluster
    boot_cluster = efi_cluster + 1

    partition.allocate(
        directory_entry(".", efi_cluster, is_directory=True)
        + directory_entry("..", 0, is_directory=True)
        + directory_entry("BOOT", boot_cluster, is_directory=True)
    )
    partition.allocate(
        directory_entry(".", boot_cluster, is_directory=True)
        + directory_entry("..", efi_cluster, is_directory=True)
        + directory_entry("BOOTAA64.EFI", loader_cluster, len(loader))
    )
    partition.write_root(
        directory_entry("EFI", efi_cluster, is_directory=True)
        + directory_entry("MINIOS.BIN", kernel_cluster, len(kernel))
        + directory_entry("SYSTEM.IMG", system_cluster, len(system))
    )
    return partition.image


def gpt_header(current, alternate, entries_lba, last_usable, disk_guid, table):
    """Encode one GPT header and its CRC over the 92-byte header."""
    header = bytearray(SECTOR)
    struct.pack_into(
        "<8sIIIIQQQQ16sQIII", header, 0,
        b"EFI PART", 0x00010000, 92, 0, 0, current, alternate, 2 + GPT_TABLE_SECTORS,
        last_usable, disk_guid.bytes_le, entries_lba, GPT_ENTRIES, GPT_ENTRY_BYTES,
        zlib.crc32(table),
    )
    struct.pack_into("<I", header, 16, zlib.crc32(header[:92]))
    return header


def disk_with_esp(partition, data_disk_bytes):
    """Wrap the ESP in a protective MBR and primary and backup GPTs."""
    partition_end = PARTITION_LBA + len(partition) // SECTOR - 1
    backup_table = partition_end + 1
    last_sector = backup_table + GPT_TABLE_SECTORS
    byte_count = (last_sector + 1) * SECTOR
    if byte_count + data_disk_bytes >= SYSTEM_BUDGET:
        raise ValueError(f"EFI and data disks exceed the {SYSTEM_BUDGET}-byte system budget")

    identity = hashlib.sha256(partition).hexdigest()
    disk_guid = uuid.uuid5(uuid.NAMESPACE_OID, "minios-disk-" + identity)
    partition_guid = uuid.uuid5(disk_guid, "EFI System Partition")
    table = bytearray(GPT_TABLE_SECTORS * SECTOR)
    struct.pack_into(
        "<16s16sQQQ72s", table, 0, EFI_SYSTEM_PARTITION.bytes_le, partition_guid.bytes_le,
        PARTITION_LBA, partition_end, 0, "MiniOS EFI".encode("utf-16le"),
    )
    image = bytearray(byte_count)
    struct.pack_into("<B3sB3sII", image, 446, 0, b"\0\x02\0", 0xEE, b"\xff\xff\xff",
                     1, last_sector)
    image[510:512] = b"\x55\xaa"
    image[SECTOR:2 * SECTOR] = gpt_header(1, last_sector, 2, partition_end, disk_guid, table)
    image[2 * SECTOR:(2 + GPT_TABLE_SECTORS) * SECTOR] = table
    image[PARTITION_LBA * SECTOR:backup_table * SECTOR] = partition
    image[backup_table * SECTOR:last_sector * SECTOR] = table
    image[last_sector * SECTOR:] = gpt_header(
        last_sector, 1, backup_table, partition_end, disk_guid, table
    )
    return image


def read_payload(path, limit, minimum=1):
    """Bounds-check the input file before reading it into host memory."""
    size = path.stat().st_size
    if not minimum <= size <= limit:
        raise ValueError(f"{path}: expected between {minimum} and {limit} bytes")
    blob = path.read_bytes()
    if len(blob) != size:
        raise ValueError(f"{path}: file size changed during read")
    return blob


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    parser.add_argument("--loader", type=Path, required=True)
    parser.add_argument("--kernel", type=Path, required=True)
    parser.add_argument("--system", type=Path, required=True)
    parser.add_argument("--kernel-limit", type=lambda text: int(text, 0), required=True)
    parser.add_argument("--system-limit", type=lambda text: int(text, 0), required=True)
    parser.add_argument("--data-disk-bytes", type=int, default=256 * 1024)
    args = parser.parse_args()
    try:
        if args.data_disk_bytes < 0:
            raise ValueError("Data disk size must be nonnegative")
        efi = read_payload(args.loader, 1024 * 1024)
        flat = read_payload(args.kernel, args.kernel_limit)
        system = read_payload(args.system, args.system_limit, 24)
        kernel = struct.pack("<8sII", b"MINIPAY1", len(flat), zlib.crc32(flat)) + flat
        image = disk_with_esp(fat_partition(efi, kernel, system), args.data_disk_bytes)
        args.output.parent.mkdir(parents=True, exist_ok=True)
        with tempfile.NamedTemporaryFile(dir=args.output.parent, delete=False) as output:
            filename = Path(output.name)
            try:
                output.write(image)
                output.close()
                os.replace(filename, args.output)
            finally:
                filename.unlink(missing_ok=True)
    except (OSError, ValueError) as error:
        parser.exit(1, f"{error}\n")


if __name__ == "__main__":
    main()
