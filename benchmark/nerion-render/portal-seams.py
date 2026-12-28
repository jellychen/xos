"""Measure sensitivity to the two aim points, with an independent radiance oracle."""

import argparse
import copy
import json
from pathlib import Path

import numpy as np


def packet(folder):
    """Read the actual native or Blender scene used for this image."""
    return json.loads((folder / "scene.json").read_bytes())


def validate(edge, interior, source):
    """Reject any changes apart from the two horizontal aim coordinates."""
    original = packet(edge)
    if (original["size"] != [640, 360] or original["denoise"] or original["bounces"] != 1
            or not original["ortho"] or original["lights"] or len(original["graphs"]) != 16):
        raise ValueError("Expected the 640 by 360 undenoised portal fixture")
    altered = copy.deepcopy(original)
    for index, x in [(5, 3.0), (6, -3.0)]:
        aim, = (node for node in altered["graphs"][index] if node["type"] == "vectorMath"
                and node["properties"]["operation"] == "SUBTRACT")
        if aim["inputs"]["vector"] != [x, 0.0, -1.0]:
            raise ValueError("Original ray bundle does not target the strip center")
        aim["inputs"]["vector"][0] += 0.25
    if (packet(interior) != altered or
            (edge / "scene.bin").read_bytes() != (interior / "scene.bin").read_bytes()):
        raise ValueError("The paired control changed unrelated data")
    if source == "frame":
        devices = [(p / "device.txt").read_text(encoding="utf-8").strip() for p in (edge, interior)]
        if not devices[0] or devices[0] != devices[1]:
            raise ValueError("Missing or different reference devices")
    else:
        first, second = (json.loads((p / "native-trials.json").read_bytes()) for p in (edge, interior))
        if (not first["device"] or first["device"] != second["device"]
                or first["gpuIntegration"] != second["gpuIntegration"]
                or first["paths"] != second["paths"]
                or first["paths"] != 640 * 360 * original["samples"]):
            raise ValueError("Different native devices or path counts")
    return original


def read_image(folder, source):
    """Preserve the linear floating-point image, including negative channels."""
    pixels = np.fromfile(folder / (source + ".bin"), "<f4").reshape(360, 640, 4)
    if not np.isfinite(pixels).all() or not np.all(pixels[:, :, 3] == 1):
        raise ValueError("Nonfinite output or unexpected coverage")
    return pixels[:, :, :3].astype(np.float64)


def stats(error):
    """Record both the mean effect and the number and location of large outliers."""
    delta = np.abs(error)
    peak = delta.max(axis=2)
    y, x = np.unravel_index(peak.argmax(), peak.shape)
    return dict(mae=float(delta.mean()), rmse=float(np.sqrt(np.mean(delta ** 2))),
                maximum=float(peak.max()), maximumXY=[int(x), int(y)],
                overPointZeroTwo=int((peak > 0.02).sum()))


def compare(edge, interior, source):
    """Evaluate all pixels and the unfiltered interior of the constant gold exit."""
    scene = validate(edge, interior, source)
    first, second = (read_image(folder, source) for folder in (edge, interior))
    # The direction changes only the point on the same flat emissive patch.
    # Keep a two-pixel guard against filtering along the portal's silhouette.
    target = np.array([0.85, 0.6, 0.09]) * np.array([0.65, 0.55, 0.3])
    region = np.s_[130:230, 170:310]
    return dict(samples=scene["samples"], seed=scene["seed"], source=source,
                imageChange=stats(first - second), target=target.tolist(),
                edgeVsTarget=stats(first[region] - target),
                interiorVsTarget=stats(second[region] - target))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("edge", type=Path)
    parser.add_argument("interior", type=Path)
    parser.add_argument("--source", default="native", choices=("frame", "native"))
    args = parser.parse_args()
    result = compare(args.edge, args.interior, args.source)
    print(json.dumps(result, indent=2))
