#!/usr/bin/env python3
"""Capture the portable raster fixtures and compare matching Nerion RGBA8 images."""

import argparse
import hashlib
import json
import struct
import subprocess
import tempfile
import zlib
from pathlib import Path


# Require the same built-in scenes on both machines, even if both runs omitted a file.
# Model and Samba fixtures need external assets and remain available in single-image mode.
SCENES = (
    "basic", "lit", "animated", "maps", "ibl-light", "ibl", "shadows", "fog", "fog-ortho",
    "clipping", "transparency", "glass", "glass-rear", "glass-uniform", "glass-msaa",
    "glass-views", "glass-dispersion", "local-clip", "local-clip-shadows", "clearcoat",
    "clearcoat-glass", "substrate", "substrate-glass", "post-color", "post-bloom",
    "post-unreal-bloom", "post-history", "post-texture", "post-cube", "post-film",
    "post-glitch", "post-clipped-views", "depth-preview", "mesh-outline", "mesh-outline-smaa",
)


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
        if zlib.crc32(body[offset + 4 : end]) != struct.unpack_from(">I", body, end)[0]:
            raise ValueError(f"{path} contains a damaged PNG chunk")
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
    else:
        raise ValueError(f"{path} is missing its PNG end marker")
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


def capture_suite(executable: Path, backend: str, output: Path) -> int:
    """Run each scenario in a fresh process and refuse to mix captures with an earlier run."""
    executable = executable.resolve(strict=True)
    output.mkdir(parents=True, exist_ok=True)
    if any((output / f"{name}.png").exists() for name in SCENES):
        raise ValueError(f"Choose a fresh capture directory, {output} contains prior images")
    failures = 0
    for name in SCENES:
        # Some tests validate retained views after SavePng. Publish only after
        # those checks pass so a failed process cannot leave a passing image.
        with tempfile.TemporaryDirectory(dir=output) as scratch:
            path = Path(scratch) / f"{name}.png"
            command = [str(executable), backend, str(path)]
            if name != "basic":
                command.append(f"--{name}")
            try:
                subprocess.run(command, check=True, timeout=120)
                read_capture(path)
                path.replace(output / path.name)
            except (subprocess.SubprocessError, OSError, ValueError, zlib.error, struct.error) as error:
                print(f"{name}: {error}")
                failures += 1
    print(f"{backend}: {len(SCENES) - failures}/{len(SCENES)} captured")
    return int(failures != 0)


def compare(reference_path: Path, actual_path: Path) -> dict:
    """Compute errors over the original RGBA bytes, with no resizing or color conversion."""
    reference_size, reference = read_capture(reference_path)
    actual_size, actual = read_capture(actual_path)
    if reference_size != actual_size:
        raise ValueError(f"Capture sizes differ: {reference_size} vs {actual_size}")
    changed_pixels = 0
    changed_channels = 0
    max_error = 0
    total_error = 0
    for i in range(0, len(reference), 4):
        pixel_changed = False
        for channel in range(i, i + 4):
            delta = abs(reference[channel] - actual[channel])
            total_error += delta
            changed_channels += bool(delta)
            pixel_changed |= bool(delta)
            max_error = max(max_error, delta)
        changed_pixels += pixel_changed
    return {
        "width": reference_size[0],
        "height": reference_size[1],
        "different_pixels": changed_pixels,
        "different_channels": changed_channels,
        "max_channel_error": max_error,
        "mae_rgba": total_error / len(reference),
        "reference_rgba_sha256": hashlib.sha256(reference).hexdigest(),
        "actual_rgba_sha256": hashlib.sha256(actual).hexdigest(),
    }


def main() -> int:
    """Compare a pair or the full suite, preserving exact matching as the default."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("reference", type=Path, help="Reference PNG, suite directory or executable")
    parser.add_argument("actual", type=Path, help="Actual PNG or capture directory")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--capture", choices=("metal", "d3d12", "gles", "vulkan"))
    mode.add_argument("--suite", action="store_true", help="Require every built-in scene")
    parser.add_argument("--max-channel-error", type=int, default=0)
    parser.add_argument("--max-different-pixels", type=int, default=0)
    parser.add_argument("--report", type=Path, help="Write the complete comparison as JSON")
    args = parser.parse_args()
    if args.capture:
        if args.report:
            parser.error("--report requires a comparison")
        try:
            return capture_suite(args.reference, args.capture, args.actual)
        except (OSError, ValueError) as error:
            parser.error(str(error))
    if not 0 <= args.max_channel_error <= 255 or args.max_different_pixels < 0:
        parser.error("Invalid comparison tolerances")

    results = {}
    for name in SCENES if args.suite else (args.reference.stem,):
        reference = args.reference / f"{name}.png" if args.suite else args.reference
        actual = args.actual / f"{name}.png" if args.suite else args.actual
        try:
            item = compare(reference, actual)
        except (OSError, ValueError, zlib.error, struct.error) as error:
            results[name] = {"passed": False, "error": str(error)}
            print(f"{name}: {error}")
            continue
        item["passed"] = (
            item["different_pixels"] <= args.max_different_pixels
            and item["max_channel_error"] <= args.max_channel_error
        )
        results[name] = item
        width, height = item["width"], item["height"]
        print(
            (f"{name}: " if args.suite else "")
            + f"{width}x{height}: {item['different_pixels']}/{width * height} pixels differ, "
            f"{item['different_channels']} channels differ, max error {item['max_channel_error']}/255"
        )
    passed = sum(item["passed"] for item in results.values())
    if args.suite:
        print(f"{passed}/{len(results)} passed")
    if args.report:
        summary = {
            "reference": args.reference.name,
            "actual": args.actual.name,
            "max_channel_error": args.max_channel_error,
            "max_different_pixels": args.max_different_pixels,
            "passed": passed,
            "total": len(results),
            "scenes": results,
        }
        args.report.parent.mkdir(parents=True, exist_ok=True)
        args.report.write_text(json.dumps(summary, indent=2) + "\n", encoding="utf-8")
    return int(passed != len(results))


if __name__ == "__main__":
    raise SystemExit(main())
