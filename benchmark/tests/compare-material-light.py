"""Compare the shared 640x400 room captures and produce a contact sheet and numeric evidence."""

import argparse
import hashlib
import json
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFont


STAGES = {"metal": "Copper  /  roughness 0.10, 0.30, 0.60",
          "glass": "Glass  /  roughness 0.02, 0.20, 0.45",
          "mixed": "Matte ceramic  /  sun and blue spot"}
ENGINES = {"metal": "Nerion High  /  Metal", "eevee": "Blender Eevee", "cycles": "Blender Cycles"}


def Read(directory, stage, engine):
    """Read the original pixel grid, accepting render_tests PPM or a lossless PNG copy."""
    name = f"{stage}-{engine}"
    for suffix in (".png", ".ppm"):
        file = directory / (name + suffix)
        if file.exists():
            with Image.open(file) as image:
                if image.size != (640, 400):
                    raise ValueError(f"Unexpected raster in {file}")
                return image.convert("RGB")
    raise FileNotFoundError(name)


def Differences(lhs, rhs):
    """Measure absolute error over individual sRGB channels in their native 8-bit scale."""
    delta = np.abs(np.asarray(lhs, dtype=np.int16) - np.asarray(rhs, dtype=np.int16))
    return {"mean": round(float(delta.mean()), 4), "p95": int(np.percentile(delta, 95)),
            "max": int(delta.max()), "pixel_fraction_above_8": round(float((delta.max(2) > 8).mean()), 6)}


def Compare(directory):
    """Retain original framing in each preview and report full-resolution differences."""
    sheet = Image.new("RGB", (1152, 860), "#18202b")
    draw = ImageDraw.Draw(sheet)
    font = ImageFont.load_default(size=18)
    for column, name in enumerate(ENGINES.values()):
        draw.text((column * 384 + 12, 10), name, font=font, fill="#ffffff")
    report = {"metric": "Absolute display-referred RGB error in 0..255, no image registration",
              "geometry": "One GLB per scene. Imported mounted camera. ACES at exposure 1.",
              "lighting": "Black world. Blender COMPAT radiometric punctual conversion. "
                          "2x1 rectangle reconstructed from named spot pose and power. "
                          "Screen-space, path traced, and shadow-map visibility can differ.",
              "settings": "640x400; native HIGH after 12 updates, Eevee 64 samples, "
                          "Cycles 96 samples with denoising and up to 12 bounces.",
              "scenes": {}}
    for row, (stage, label) in enumerate(STAGES.items()):
        y = 44 + 273 * row
        draw.text((12, y), label, font=font, fill="#dee5ee")
        frames = {name: Read(directory, stage, name) for name in (*ENGINES, "gles", "vulkan")}
        for column, name in enumerate(ENGINES):
            sheet.paste(frames[name].resize((384, 240), Image.Resampling.LANCZOS),
                        (384 * column, y + 26))
        report["scenes"][stage] = {
            "asset_sha256": hashlib.sha256((directory / (stage + ".glb")).read_bytes()).hexdigest(),
            "native_vs_reference": {backend: {ref: Differences(frames[backend], frames[ref])
                                              for ref in ("eevee", "cycles")}
                                    for backend in ("metal", "gles", "vulkan")},
            "backend_vs_metal": {backend: Differences(frames[backend], frames["metal"])
                                 for backend in ("gles", "vulkan")}}
        # Center patches remain inside the silhouette and isolate the transmitted stripe
        # pattern or reflected highlight from the surrounding wall and floor.
        if stage in ("metal", "glass"):
            patches = {}
            for x in (135, 320, 505):
                box = (x - 30, 185, x + 30, 236)
                patches[str(x)] = {"box_xyxy_exclusive": box, **{
                    ref: Differences(frames["metal"].crop(box), frames[ref].crop(box))
                    for ref in ("eevee", "cycles")}}
            report["scenes"][stage]["sphere_centers_left_to_right"] = patches
    sheet.save(directory / "material-light-comparison.png")
    (directory / "material-light-evidence.json").write_text(json.dumps(report, indent=2) + "\n")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path)
    Compare(parser.parse_args().directory)
