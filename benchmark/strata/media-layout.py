"""Partition identical source prefixes into different file counts for I/O controls."""

import argparse
import csv
import hashlib
from pathlib import Path


def stage(stream, root, kind, count, writer):
    """Write independent equal-sized chunks, preserving the original byte order."""
    folder = root / kind
    folder.mkdir()
    width = len(stream) // count
    if not width or width % 65536 or width * count != len(stream):
        raise ValueError("Each file must hold a whole number of 64 KiB chunks")
    for i in range(count):
        name = f"m{i:06d}.bin"
        chunk = stream[i * width:(i + 1) * width]
        if (folder / name).write_bytes(chunk) != width:
            raise OSError("Short write")
        writer.writerow([kind, name, width, hashlib.sha256(chunk).hexdigest()])


def main():
    """Hold the media bytes constant when changing file size and fan-out."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--kind", choices=["audio", "image", "video"], default="video")
    parser.add_argument("--sizes", type=int, nargs="+", default=[64, 512], help="Total MiB")
    parser.add_argument("--files", type=int, nargs="+", default=[1, 16, 128, 2048])
    args = parser.parse_args()
    if min(args.sizes + args.files) <= 0:
        parser.error("Positive sizes and file counts required")
    limit = max(args.sizes) << 20
    with (args.source / "manifest.csv").open() as manifest:
        media = [r for r in csv.DictReader(manifest) if r["kind"] == args.kind]
    stream = bytearray()
    for row in media:
        name = row["name"]
        if name != Path(name).name or not name.startswith("m"):
            raise ValueError("Invalid filename")
        data = (args.source / args.kind / name).read_bytes()
        if hashlib.sha256(data).hexdigest() != row["sha256"]:
            raise ValueError("Source changed")
        stream.extend(memoryview(data)[:limit - len(stream)])
        if len(stream) == limit:
            break
    if len(stream) != limit:
        parser.error("Insufficient unique input, reduce --sizes")
    args.output.mkdir()
    with (args.output / "manifest.csv").open("x", newline="") as output:
        writer = csv.writer(output, lineterminator="\n")
        writer.writerow(["kind", "name", "bytes", "sha256"])
        for size in args.sizes:
            prefix = memoryview(stream)[:size << 20]
            print(size, hashlib.sha256(prefix).hexdigest(), flush=True)
            for count in args.files:
                if len(prefix) >= count * 65536:
                    stage(prefix, args.output, f"{args.kind}-{size}-{count}", count, writer)


if __name__ == "__main__":
    main()
