"""Compare ten textured Principled materials with a fresh Blender studio render."""

import argparse
import hashlib
import json
from pathlib import Path
import runpy
import struct
import sys
import zlib

import bpy
import numpy as np


NODES = ("brick", "checker", "gabor", "gradient", "magic",
         "noise", "voronoi", "wave", "whiteNoise", "image")


def save_preview(path, image):
    """Encode the native linear readback for display without altering comparison inputs."""
    height, width, _ = image.shape
    rgb = np.clip(image[..., :3], 0, 1)
    display = np.where(rgb <= 0.0031308, 12.92 * rgb, 1.055 * np.power(rgb, 1 / 2.4) - 0.055)
    pixels = np.rint(display * 255).astype("u1")

    def chunk(tag, data):
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data))

    header = struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)
    lines = b"".join(b"\0" + row.tobytes() for row in pixels)
    path.write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header) + chunk(b"sRGB", b"\0")
                     + chunk(b"IDAT", zlib.compress(lines)) + chunk(b"IEND", b""))


def check_scene(packet, live, samples):
    """Require all UV graphs and their photograph on the same camera and lighting rig."""
    if (packet["size"] != [1280, 512] or not packet["ortho"] or packet["bounces"]
            or packet["samples"] != (1 if live else samples) or packet["denoise"]
            or len(packet["lights"]) != 3 or len(packet["images"]) != 1
            or len(packet["graphs"]) != len(NODES)):
        raise ValueError("Unexpected gallery inputs")
    for name, graph in zip(NODES, packet["graphs"]):
        active, pending = set(), [len(graph) - 1]
        while pending:
            index = pending.pop()
            if index not in active:
                if not 0 <= index < len(graph):
                    raise ValueError(f"Invalid shader link on {name}")
                active.add(index)
                pending.extend(n for n, _ in graph[index]["links"].values())
        if not {"uvMap", "mapping", name, "principled", "output"} <= {graph[i]["type"] for i in active}:
            raise ValueError(f"Disconnected {name} material")


def compare(folder, backend, reference_folder, samples=12, png=False):
    """Measure every pixel and each sphere interior separately in scene-linear space."""
    live = backend == "EEVEE"
    packet = json.loads((folder / "scene.json").read_bytes())
    check_scene(packet, live, samples)
    if folder == reference_folder:
        render = runpy.run_path(str(Path(__file__).parent / "reference/render.py"))["render"]
        render(folder, backend, high_quality_normals=live)
    else:
        for name in ("scene.json", "scene.bin"):
            if (reference_folder / name).read_bytes() != (folder / name).read_bytes():
                raise ValueError(f"Gallery {folder.name} differs from the reference input {name}")
    shape = (512, 1280, 4)
    native = np.fromfile(folder / "native.bin", "u1" if live else "<f4").reshape(shape).astype("d")
    reference = np.fromfile(reference_folder / "frame.bin", "<f4").reshape(shape).astype("d")
    if not np.isfinite(native).all() or not np.isfinite(reference).all():
        raise ValueError("Nonfinite texture gallery frame")
    if live:
        native /= 255
        reference = np.rint(np.clip(reference, 0, 1) * 255) / 255
    if png:
        save_preview(folder / "native.png", native)
        save_preview(folder / "reference.png", reference)
    threshold = 0 if live else 1.e-4
    delta = np.abs(native - reference)

    def stats(error):
        rgb = error[..., :3]
        return dict(pixels=rgb.size // 3, rgbMAE=float(rgb.mean()), p99=float(np.quantile(rgb, 0.99)),
                    maximum=float(error.max()), failedPixels=int((error.max(axis=-1) > threshold).sum()))

    y, x = np.indices((256, 256)) + 0.5
    inner = (x - 128)**2 + (y - 128)**2 < 96**2
    panels = []
    for index, name in enumerate(NODES):
        row, column = divmod(index, 5)
        region = np.s_[256*row:256*(row+1), 256*column:256*(column+1)]
        for image in (native, reference):
            if np.ptp(image[region][inner, :3].mean(axis=1)) < 0.04:
                raise ValueError(f"Missing shading on {name}")
        panels.append(dict(node=name, interior=stats(delta[region][inner]), **stats(delta[region])))
    result = dict(blender=bpy.app.version_string, engine=backend, samples=packet["samples"],
                  reference=reference_folder.name,
                  frameSHA256=hashlib.sha256((reference_folder / "frame.bin").read_bytes()).hexdigest(),
                  threshold=threshold, panels=panels, **stats(delta))
    result["strictPassed"] = result["failedPixels"] == 0
    (folder / "gallery.json").write_text(json.dumps(result, indent=2, allow_nan=False),
                                         encoding="utf-8")
    print(folder.name, {k: v for k, v in result.items() if k != "panels"}, flush=True)
    return result["strictPassed"]


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("engine", choices=("CPU", "EEVEE"))
    parser.add_argument("captures", type=Path, nargs="+")
    parser.add_argument("--samples", type=int, help="Expected samples per pixel for path tracing")
    parser.add_argument("--png", action="store_true", help="Save display previews of both readbacks")
    parser.add_argument("--strict", action="store_true", help="Require every pixel to agree")
    args = parser.parse_args(sys.argv[sys.argv.index("--") + 1:])
    if args.samples is not None and (args.samples <= 0 or args.engine != "CPU"):
        parser.error("--samples requires a positive path sampling budget and the CPU reference")
    results = [compare(path, args.engine, args.captures[0], args.samples or 12, args.png)
               for path in args.captures]
    if args.strict and not all(results):
        raise RuntimeError("Gallery pixels differ from Blender")
