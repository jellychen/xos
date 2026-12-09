"""Compare paired linear native AO captures with the Cycles finite-radius AO reference.

Pass the directory produced by cube-ao-reference.py. Put render_tests captures in it
as {high,low}-{metal,gles,vulkan}-{open,occluded}.png or .ppm.
"""

import argparse
import json
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw


def Read(directory, name):
    """Read a single linear channel of the neutral material."""
    for extension in (".png", ".ppm"):
        path = directory / (name + extension)
        if path.exists():
            with Image.open(path) as image:
                return np.asarray(image.convert("RGB"), dtype=np.float32)[:, :, 0]
    raise FileNotFoundError(name)


def Stats(visibility, reference, mask):
    """Report average visibility, unsigned errors and signed bias inside a common mask."""
    error = visibility[mask] - reference[mask]
    return {
        "pixels": int(mask.sum()),
        "native_mean": float(visibility[mask].mean()),
        "cycles_mean": float(reference[mask].mean()),
        "mae": float(np.abs(error).mean()),
        "p95_abs": float(np.percentile(np.abs(error), 95)),
        "bias": float(error.mean()),
    }


def Gray(values):
    """Encode a linear visibility figure from black (blocked) to white (open)."""
    return Image.fromarray(np.rint(255 * values.clip(0, 1)).astype(np.uint8)).convert("RGB")


def Compare(directory):
    """Discard the clear background and measure regions defined by the reference alone."""
    sheet = Image.new("RGB", (1152, 544), "#17212a")
    draw = ImageDraw.Draw(sheet)
    report = {"metric": "Linear AO visibility. Native = AO-on / AO-off, excluding black clear. "
                        "Strong occlusion = reference visibility below 0.80. Error in [0,1].",
              "settings": "640x400. Same GLB mesh/camera. AO radius 0.55 world units. "
                          "Cycles 64 samples, 32 AO rays; native stock HIGH.",
              "shots": {}}
    for i, shot in enumerate(("high", "low")):
        reference = np.load(directory / f"{shot}-cycles.npy")
        report["shots"][shot] = {}
        for backend in ("metal", "gles", "vulkan"):
            opened = Read(directory, f"{shot}-{backend}-open")
            shaded = Read(directory, f"{shot}-{backend}-occluded")
            if opened.shape != reference.shape or shaded.shape != reference.shape:
                raise ValueError("Expected matching native and reference grids")
            surface = opened > 0
            visibility = np.divide(shaded, opened, out=np.zeros_like(shaded), where=surface)
            report["shots"][shot][backend] = {
                "visible_surfaces": Stats(visibility, reference, surface),
                "strong_occlusion": Stats(visibility, reference, surface & (reference < 0.80)),
            }
            if backend == "metal":
                error = np.where(surface, np.abs(visibility - reference), 0)
                for col, (label, values) in enumerate((
                    ("Nerion High / Metal", visibility),
                    ("Cycles", reference),
                    ("Absolute error / black = 0, white = 1", error),
                )):
                    x, y = 384 * col, 272 * i
                    draw.text((x + 8, y + 8), f"{shot.upper()}  |  {label}", fill="white")
                    sheet.paste(Gray(values).resize((384, 240), Image.Resampling.LANCZOS), (x, y + 28))
    sheet.save(directory / "cube-ao-comparison.png")
    (directory / "cube-ao-evidence.json").write_text(json.dumps(report, indent=2) + "\n")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path)
    Compare(parser.parse_args().directory)
