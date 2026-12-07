"""Compare retained Skia and skeletal scene PNGs exported by render_tests."""

import argparse
from itertools import combinations
from pathlib import Path
import struct
import zlib


BACKENDS = ("metal", "gles", "vulkan")
POSES = ("0.25", "1.10")
EXTENTS = {"": (960, 640), "-Stage": (960, 640), "-Character": (614, 525), "-HUD": (960, 640)}


def read_rgba(path: Path, extent: tuple[int, int]) -> bytes:
    """Read the RGBA8, unfiltered PNG scanlines emitted by Nerion's exporter."""
    data = path.read_bytes()
    width, height = extent
    header = struct.pack(">I4sIIBBBBB", 13, b"IHDR", width, height, 8, 6, 0, 0, 0)
    if data[:8] != b"\x89PNG\r\n\x1a\n" or data[8:29] != header:
        raise ValueError(f"Expected a {width}×{height} RGBA8 PNG in {path}")
    offset = 8
    compressed = bytearray()
    while offset + 12 <= len(data):
        size, kind = struct.unpack_from(">I4s", data, offset)
        end = offset + size + 12
        if end > len(data):
            raise ValueError(f"Truncated PNG chunk in {path}")
        if kind == b"IDAT":
            compressed.extend(data[offset + 8:end - 4])
        if kind == b"IEND":
            break
        offset = end
    scanlines = zlib.decompress(compressed)
    stride = width * 4 + 1
    if kind != b"IEND" or len(scanlines) != height * stride or any(scanlines[::stride]):
        raise ValueError(f"Invalid Nerion PNG scanlines in {path}")
    return b"".join(
        scanlines[start + 1:start + stride] for start in range(0, len(scanlines), stride)
    )


def verify_layers(captures: dict[tuple[str, str], bytes], backend: str) -> None:
    """Verify animation moves the silhouette while the two Skia layers stay fixed."""
    first, second = POSES
    for layer in ("-Stage", "-HUD"):
        if captures[first, layer] != captures[second, layer]:
            raise ValueError(f"{backend} {layer[1:]} changed between poses")
    previous = captures[first, "-Character"][3::4]
    current = captures[second, "-Character"][3::4]
    animated = sum(a != b for a, b in zip(previous, current))
    hud = captures[first, "-HUD"][3::4]
    empty, opaque = hud.count(0), hud.count(255)
    if animated < 20_000 or not (empty and opaque and empty + opaque < len(hud)):
        raise ValueError(f"{backend} capture lacks the animated silhouette or translucent HUD")
    for pose in POSES:
        if captures[pose, ""][3::4].count(255) != 960 * 640:
            raise ValueError(f"{backend} {pose} has holes in the stage composite")
    print(f"{backend}: Skia unchanged across poses, {animated} animated silhouette pixels")


def compare(directory: Path) -> None:
    """Compare identical inputs on all backend pairs, with a bounded raster tolerance."""
    captures = {
        backend: {
            (pose, layer): read_rgba(directory / f"{backend}-{pose}{layer}.png", extent)
            for pose in POSES
            for layer, extent in EXTENTS.items()
        }
        for backend in BACKENDS
    }
    for backend, images in captures.items():
        verify_layers(images, backend)

    for first, second in combinations(BACKENDS, 2):
        for pose in POSES:
            for layer in EXTENTS:
                a, b = captures[first][pose, layer], captures[second][pose, layer]
                rgb = [abs(x - y) for c in range(3) for x, y in zip(a[c::4], b[c::4])]
                mean = sum(rgb) / len(rgb)
                outliers = sum(delta > 8 for delta in rgb)
                alpha = max(abs(x - y) for x, y in zip(a[3::4], b[3::4]))
                label = f"{first}/{second} {pose} {layer[1:] or 'Composite'}"
                print(
                    f"{label}: RGB mean {mean:.5f}/255, {outliers} above 8/255, "
                    f"alpha max {alpha}/255"
                )
                # A small number of raster-edge pixels may differ by more than a color step.
                if mean > 0.10 or outliers > len(rgb) / 1000 or alpha > 1:
                    raise ValueError(f"{label} exceeded the matched-backend image tolerance")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("captures", type=Path)
    compare(parser.parse_args().captures)
