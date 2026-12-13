"""Compare paired linear native AO captures with the Cycles finite-radius AO reference.

Pass the directory produced by cube-ao-reference.py. Put render_tests captures in it
as {high,low}-{metal,gles,vulkan,d3d12}-{open,occluded}.png or .ppm.
Historical three-backend directories are accepted. Any D3D12 capture requires the full set.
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


def FlatGradientError(visibility, reference, surface):
    """Measure local fluctuations where adjacent reference pixels differ by at most 0.02."""
    errors = []
    for axis in (0, 1):
        a = np.moveaxis(reference, axis, 0)
        v = np.moveaxis(visibility, axis, 0)
        mask = np.moveaxis(surface, axis, 0)
        step = np.diff(a, axis=0)
        valid = mask[1:] & mask[:-1] & (np.abs(step) <= 0.02)
        errors.append(np.abs(np.diff(v, axis=0) - step)[valid])
    return float(np.concatenate(errors).mean())


def Gray(values):
    """Encode a linear visibility figure from black (blocked) to white (open)."""
    return Image.fromarray(np.rint(255 * values.clip(0, 1)).astype(np.uint8)).convert("RGB")


def Compare(directory, previous=None):
    """Discard the clear background and measure regions defined by the reference alone."""
    has_eevee = all((directory / f"{shot}-eevee.npy").exists() for shot in ("high", "low"))
    columns = 3 + int(has_eevee) + int(previous is not None)
    sheet = Image.new("RGB", (384 * columns, 544), "#17212a")
    draw = ImageDraw.Draw(sheet)
    report = {"metric": "Linear AO visibility. Native = AO-on / AO-off, excluding black clear. "
                        "Strong occlusion = reference visibility below 0.80. Error in [0,1]. "
                        "Flat gradient MAE uses horizontal and vertical surface pairs with a reference "
                        "visibility difference of at most 0.02.",
              "settings": "640x400. Same GLB mesh/camera. AO radius 0.55 world units. "
                          "Cycles 64 samples, 32 AO rays; native stock HIGH.",
              "shots": {}}
    backends = ["metal", "gles", "vulkan"]
    if any(directory.glob("*-d3d12-*")):
        backends.append("d3d12")
    for i, shot in enumerate(("high", "low")):
        reference = np.load(directory / f"{shot}-cycles.npy")
        report["shots"][shot] = {}
        for backend in backends:
            opened = Read(directory, f"{shot}-{backend}-open")
            shaded = Read(directory, f"{shot}-{backend}-occluded")
            if opened.shape != reference.shape or shaded.shape != reference.shape:
                raise ValueError("Expected matching native and reference grids")
            surface = opened > 0
            visibility = np.divide(shaded, opened, out=np.zeros_like(shaded), where=surface)
            report["shots"][shot][backend] = {
                "visible_surfaces": Stats(visibility, reference, surface),
                "flat_gradient_mae": FlatGradientError(visibility, reference, surface),
                "strong_occlusion": Stats(visibility, reference, surface & (reference < 0.80)),
            }
            if backend == "metal":
                error = np.where(surface, np.abs(visibility - reference), 0)
                panels = []
                candidates = {}
                if previous is not None:
                    old_open = Read(previous, f"{shot}-metal-open")
                    old_ao = Read(previous, f"{shot}-metal-occluded")
                    if not np.array_equal(old_open, opened):
                        raise ValueError("AO-off controls differ; cannot compare the two versions")
                    old = np.divide(old_ao, old_open, out=np.zeros_like(old_ao), where=surface)
                    panels.append(("Nerion High / before", old))
                    candidates["before_metal"] = old
                panels.append(("Nerion High / Metal", visibility))
                if has_eevee:
                    eevee = np.load(directory / f"{shot}-eevee.npy")
                    panels.append(("Blender Eevee 5.1.2", eevee))
                    candidates["eevee"] = eevee
                for key, candidate in candidates.items():
                    report["shots"][shot][key] = {
                        "visible_surfaces": Stats(candidate, reference, surface),
                        "flat_gradient_mae": FlatGradientError(candidate, reference, surface),
                        "strong_occlusion": Stats(candidate, reference, surface & (reference < 0.80)),
                    }
                panels.extend((("Cycles", reference), ("Nerion absolute error / 0 to 1", error)))
                for col, (label, values) in enumerate(panels):
                    x, y = 384 * col, 272 * i
                    draw.text((x + 8, y + 8), f"{shot.upper()}  |  {label}", fill="white")
                    sheet.paste(Gray(values).resize((384, 240), Image.Resampling.LANCZOS), (x, y + 28))
    sheet.save(directory / "cube-ao-comparison.png")
    (directory / "cube-ao-evidence.json").write_text(json.dumps(report, indent=2) + "\n")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path)
    parser.add_argument("--previous", type=Path, help="Directory of matched previous Metal captures")
    args = parser.parse_args()
    Compare(args.directory, args.previous)
