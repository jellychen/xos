"""Reconstruct runtime Ray Portal graphs and verify transport and the EEVEE preview."""

import json
from pathlib import Path
import runpy
import sys

import bpy
import numpy as np


def expected(live):
    """Independent center-patch oracle for the four independently colored exit strips."""
    red, green, blue, gold = colors = np.array([
        [0.78, 0.11, 0.08], [0.05, 0.72, 0.19], [0.06, 0.23, 0.84], [0.85, 0.6, 0.09]])
    tint = np.array([0.65, 0.55, 0.3])
    spatial = np.array([0.44, 0.5, 0.7])
    mix = np.array([0.08, 0.15, 0.27]) * 0.375
    add = np.array([0.22, 0.12, 0.15])
    if live:
        # Average transmittance multiplies the same screen pixel, including
        # additive emission. The two last-row portals share one tint.
        transmission = [1, 1/3, 1/3, 1/3, tint.mean(), tint.mean(), spatial.mean(),
                        0.75, tint.mean() * 0.625, 0.35, 0.5, 1]
        patches = np.tile(colors, (3, 1)) * np.array(transmission)[:, None]
        patches[8] += mix
        patches[9] += add
        return patches
    return np.array([
        red, gold * [1, 0, 0], green * [0, 1, 0], blue * [0, 0, 1],
        green * tint, gold * tint, red * spatial, red * 0.75,
        mix + 0.625 * blue * tint, add + 0.35 * gold, 0.375 * red + 0.125 * green,
        tint * (red + blue)])


def patches(frame):
    """Avoid silhouette filtering while keeping the center of the spatial gradient symmetric."""
    scale = frame.shape[1] // 160
    return np.array([frame[(y-8)*scale:(y+8)*scale, (x-8)*scale:(x+8)*scale, :3].mean(axis=(0, 1))
                     for y in (15, 45, 75) for x in (20, 60, 100, 140)])


def compare(root, backend, *, overlay=False):
    """Measure unclipped path radiance or the actual 8-bit forward attachment."""
    packet = json.loads((root / "scene.json").read_bytes())
    live = backend == "EEVEE"
    graphs = packet["graphs"]
    portals = [node for graph in graphs for node in graph if node["type"] == "rayPortal"]
    if (backend not in ("CPU", "EEVEE") or packet["size"] != ([1280, 720] if live else [160, 90])
            or packet["samples"] != 128 or packet["bounces"] != 0 or packet["denoise"]
            or packet["lights"] or not packet["ortho"]):
        raise ValueError("Unexpected portal capture or camera")
    if overlay:
        types = {node["type"] for graph in graphs for node in graph}
        if (not live or packet["faces"] != 14 or
                not {"transparent", "rayPortal", "mixSurface", "addSurface", "emission"} <= types):
            raise ValueError("Missing transparent, emitting or transmitting overlay")
    elif (len(graphs) != 16 or len(portals) != 14
          or not any(set(node["links"]) == {"position", "direction", "color"} for node in portals)
          or not any(node["inputs"].get("position") == [0, 0, 0] for node in portals)):
        raise ValueError("Unexpected portal graph wiring")
    host = runpy.run_path(str(Path(__file__).parent / "reference/render.py"))
    host["render"](root, backend)
    width, height = packet["size"]
    shape = height, width, 4
    frame = np.fromfile(root / "native.bin", "u1" if live else "<f4").reshape(shape).astype("d")
    reference = np.fromfile(root / "frame.bin", "<f4").reshape(shape).astype("d")
    if not np.isfinite(frame).all() or not np.isfinite(reference).all():
        raise RuntimeError("Nonfinite portal radiance")
    if live:
        frame /= 255
        reference = np.rint(np.clip(reference, 0, 1) * 255) / 255
    if overlay:
        # Half coverage with half transmission leaves three quarters of the backdrop.
        target = np.array([[0.5, 0, 0], [0, 0, 0], [0, 0, 0.75], [0, 0.125, 0.75]])
        native, measured = patches(frame)[4:8], patches(reference)[4:8]
    else:
        target = expected(live)
        native, measured = patches(frame), patches(reference)
    delta = np.abs(frame - reference)
    rgb = delta[:, :, :3]
    # The last two exit choices are stochastic. Retain individual outliers,
    # and also check their means independently against the known exit colors.
    outliers = delta.max(axis=2) > (1.000001 / 255 if live else 1e-4)
    analytic = np.abs(native - target)
    result = dict(blender=bpy.app.version_string, backend=backend, size=packet["size"],
                  samples=packet["samples"], bounces=packet["bounces"], cells=len(target),
                  nativeMeans=native.tolist(), referenceMeans=measured.tolist(), expected=target.tolist(),
                  rgbMAE=float(rgb.mean()), rgbMaximum=float(rgb.max()),
                  rgbRMSE=float(np.sqrt((rgb * rgb).mean())), p99=float(np.percentile(rgb, 99)),
                  regionMaximum=float(np.abs(native - measured).max()),
                  oracleMaximum=float(analytic.max()), referenceOracleMaximum=float(np.abs(measured - target).max()),
                  alphaMaximum=float(delta[:, :, 3].max()), testedPixels=outliers.size,
                  strictFailedPixels=int(outliers.sum()), strictPassed=not outliers.any())
    result["passed"] = (result["rgbMAE"] < 0.02 and result["regionMaximum"] < 0.02
                        and result["alphaMaximum"] < 1e-5 and result["oracleMaximum"] < 0.005)
    (root / "portal.json").write_text(json.dumps(result, indent=2), encoding="utf-8")
    print(root.name, {k: v for k, v in result.items() if not isinstance(v, list)})
    if live and not overlay:
        return compare(root / "overlay", backend, overlay=True) and result["passed"]
    return result["passed"]


if __name__ == "__main__":
    device, *captures = sys.argv[sys.argv.index("--") + 1:]
    outcomes = [compare(Path(path), device) for path in captures]
    if not outcomes or not all(outcomes):
        raise RuntimeError("Portal comparison failed")
