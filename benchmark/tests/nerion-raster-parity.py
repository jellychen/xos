#!/usr/bin/env python3
"""Report RGBA differences between two Nerion SavePng captures."""

import argparse
import struct
import zlib
from pathlib import Path


def read_capture(path: Path) -> tuple[tuple[int, int], bytearray]:
    """Decode Nerion's noninterlaced RGBA8 output without a third-party image library."""
    body = path.read_bytes()
    if body[:8] != b"\x89PNG\r\n\x1a\n":
        raise ValueError(f"{path} is not a PNG capture")
    offset = 8
    dimensions = None
    compressed = bytearray()
    while offset + 12 <= len(body):
        length, kind = struct.unpack_from(">I4s", body, offset)
        end = offset + 8 + length
        if end + 4 > len(body):
            raise ValueError(f"{path} contains a truncated PNG chunk")
        data = body[offset + 8 : end]
        if kind == b"IHDR":
            width, height, depth, color, compression, filtering, interlace = struct.unpack(
                ">IIBBBBB", data
            )
            if (depth, color, compression, filtering, interlace) != (8, 6, 0, 0, 0):
                raise ValueError(f"{path} must be a noninterlaced Nerion RGBA8 capture")
            dimensions = (width, height)
        elif kind == b"IDAT":
            compressed.extend(data)
        elif kind == b"IEND":
            break
        offset = end + 4
    if dimensions is None:
        raise ValueError(f"{path} has no image header")
    width, height = dimensions
    stride = width * 4 + 1
    raw = zlib.decompress(compressed)
    if len(raw) != stride * height:
        raise ValueError(f"{path} has an incomplete image")
    pixels = bytearray()
    for row in range(0, len(raw), stride):
        if raw[row] != 0:
            raise ValueError(f"{path} was not exported by Nerion's unfiltered PNG writer")
        pixels.extend(raw[row + 1 : row + stride])
    return dimensions, pixels


def main() -> int:
    """Require a pixel-perfect comparison by default or apply explicit fixture tolerances."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("reference", type=Path)
    parser.add_argument("actual", type=Path)
    parser.add_argument("--max-channel-error", type=int, default=0)
    parser.add_argument("--max-different-pixels", type=int, default=0)
    args = parser.parse_args()
    reference_size, reference = read_capture(args.reference)
    actual_size, actual = read_capture(args.actual)
    if reference_size != actual_size:
        print(f"Capture sizes differ: {reference_size} vs {actual_size}")
        return 1
    changed_pixels = 0
    changed_channels = 0
    max_error = 0
    for i in range(0, len(reference), 4):
        pixel_changed = False
        for channel in range(i, i + 4):
            delta = abs(reference[channel] - actual[channel])
            changed_channels += bool(delta)
            pixel_changed |= bool(delta)
            max_error = max(max_error, delta)
        changed_pixels += pixel_changed
    width, height = reference_size
    print(
        f"{width}x{height}: {changed_pixels}/{width * height} pixels differ, "
        f"{changed_channels} channels differ, max error {max_error}/255"
    )
    return int(
        changed_pixels > args.max_different_pixels or max_error > args.max_channel_error
    )


if __name__ == "__main__":
    raise SystemExit(main())
