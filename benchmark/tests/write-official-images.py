"""Save lossless per-pose captures and absolute RGB differences from an official example."""

import json
import sys
from pathlib import Path

from PIL import Image, ImageChops, ImageDraw, ImageStat


def ReadSheet(path, count):
    """Reject incomplete sheets before splitting them into the shared 640×432 poses."""
    with Image.open(path) as image:
        if image.mode != "RGB" or image.size != (640, 432 * count):
            raise ValueError(f"Unexpected image extent or channels in {path}")
        return image.copy()


def WriteFrames(folder, ticks, stock, paths, backends=("metal", "gles", "vulkan")):
    """Compare every available backend independently to the original WebGL frame."""
    folder.mkdir(parents=True, exist_ok=True)
    sheets = {"three": ReadSheet(stock, len(ticks))}
    sheets.update((path.stem, ReadSheet(path, len(ticks))) for path in paths)
    metrics = []
    for index, tick in enumerate(ticks):
        prefix = f"frame-{tick}"
        bounds = (0, 432 * index, 640, 432 * (index + 1))
        preview = Image.new("RGB", (320 * (1 + len(backends)), 494), "#18202b")
        labels = ImageDraw.Draw(preview)
        row = {"frame": tick, "comparison": f"{prefix}.png", "backends": {}}
        reference = sheets["three"].crop(bounds)
        for column, name in enumerate(("three", *backends)):
            x = column * 320
            labels.text((x + 8, 7), {"three": "Three.js r187", "metal": "Metal",
                        "gles": "GLES / ANGLE", "vulkan": "Vulkan", "d3d12": "D3D12"}[name], fill="white")
            if name not in sheets:
                labels.text((x + 8, 32), "No capture", fill="white")
                continue
            capture = sheets[name].crop(bounds)
            filename = f"{prefix}-{name}.png"
            capture.save(folder / filename)
            preview.paste(capture.resize((320, 216), Image.Resampling.BOX), (x, 26))
            if name == "three":
                row["reference"] = filename
                labels.text((8, 254), f"Frame {tick}   /   absolute RGB difference x8", fill="white")
                continue
            delta = ImageChops.difference(capture, reference)
            peak = ImageChops.lighter(ImageChops.lighter(delta.getchannel(0), delta.getchannel(1)),
                                      delta.getchannel(2))
            mean = sum(ImageStat.Stat(delta).mean) / 3
            outlier = 100 * sum(peak.histogram()[9:]) / (640 * 432)
            difference = f"{prefix}-{name}-difference-x8.png"
            heatmap = delta.point(lambda value: min(255, 8 * value))
            heatmap.save(folder / difference)
            preview.paste(heatmap.resize((320, 216), Image.Resampling.BOX), (x, 275))
            labels.text((x + 8, 253), f"mean {mean:.4f}/255   >8: {outlier:.3f}%", fill="white")
            row["backends"][name] = {"image": filename, "difference": difference,
                "meanAbsoluteRgb": mean, "pixelsAbove8Percent": outlier,
                "maxChannelError": peak.getextrema()[1]}
        preview.save(folder / row["comparison"])
        metrics.append(row)
    return metrics


if __name__ == "__main__":
    destination, frames, reference, *samples = sys.argv[1:]
    selected = ("metal", "gles", "vulkan")
    if samples[:1] == ["--backends"]:
        selected = samples[1].split(",")
        samples = samples[2:]
    print(json.dumps(WriteFrames(Path(destination), json.loads(frames), Path(reference),
                                 [Path(path) for path in samples], selected)))
