"""Render a matched Cycles reference and compare unclipped linear RGB samples."""

import argparse
import hashlib
import json
from pathlib import Path
import runpy
import sys

import bpy
import numpy as np


HERE = Path(__file__).resolve().parent
save_preview = runpy.run_path(str(HERE / "texture-gallery.py"))["save_preview"]


def compare(folder, curves):
    """Keep the mesh comparison separate from the optional native hair appearance study."""
    packet = json.loads((folder / "scene.json").read_bytes())
    width, height = packet["size"]
    if (not packet["ortho"] or len(packet["lights"]) != 3 or packet["samples"] < 1
            or packet["denoise"] or packet["bounces"] != 2):
        raise ValueError("Unexpected studio or integration settings")
    nodes = [n for graph in packet["graphs"] for n in graph]
    hair = (folder / "strands.bin").exists()
    if hair:
        if sum(n["type"] == "principled" for n in nodes) != 4:
            raise ValueError("Missing groom tones")
    elif {n["properties"]["distribution"] for n in nodes if n["type"] == "sheen"} != {
            "ASHIKHMIN", "MICROFIBER"}:
        raise ValueError("The sphere and sheet require both sheen models")

    def load(name):
        """Reject truncated captures, nonfinite radiance and blank renders."""
        pixels = np.fromfile(folder / (name + ".bin"), "<f4").reshape(height, width, 4)
        if not np.isfinite(pixels).all() or np.ptp(pixels[:, :, :3]) < 0.1:
            raise ValueError(f"Invalid {name} frame")
        return pixels

    native = load("native")
    save_preview(folder / "native.png", native)
    runpy.run_path(str(HERE / "reference/render.py"))["render"](folder, "CPU")
    reference = load("frame")
    save_preview(folder / "cycles.png", reference)
    save_preview(folder / "pair.png", np.concatenate([native, reference], axis=1))
    if curves:
        if not hair:
            raise ValueError("A native curve study requires a groom")
        runpy.run_path(str(HERE / "hair-reference.py"))["render"](folder, curves)
        save_preview(folder / "curves.png", load("hair-curves"))

    # Measure before clipping highlights or applying the display transfer.
    error = np.abs(native[:, :, :3].astype(np.float64) - reference[:, :, :3])
    report = dict(blender=bpy.app.version_string, samples=packet["samples"],
                  bounces=packet["bounces"], size=packet["size"], meshHair=hair,
                  comparison="same triangles, world, lights, materials and camera",
                  rgbMAE=float(error.mean()), rgbRMSE=float(np.sqrt(np.mean(error**2))),
                  p99=float(np.percentile(error, 99)), maximum=float(error.max()),
                  failedPixels=int(np.count_nonzero(error.max(axis=2) > 1e-4)), threshold=1e-4,
                  sha256={name: hashlib.sha256((folder / name).read_bytes()).hexdigest()
                          for name in ("scene.json", "scene.bin", "native.bin", "frame.bin")})
    if curves:
        report["additionalCurveStudy"] = dict(samples=curves, bounces=3, model="Chiang",
                                               includedInComparison=False)
    (folder / "comparison.json").write_text(json.dumps(report, indent=2), encoding="utf-8")
    print(folder.name, "linear RGB MAE", report["rgbMAE"], flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path)
    parser.add_argument("--curves", type=int, default=0, help="Additional Cycles hair samples")
    options = parser.parse_args(sys.argv[sys.argv.index("--") + 1:])
    if options.curves < 0:
        parser.error("Expected a nonnegative curve sample count")
    compare(options.folder.resolve(), options.curves)
