"""Compare Ambient Occlusion graphs with Cycles or EEVEE and analytic visibility."""

import json
from pathlib import Path
import runpy
import sys

import bpy
import numpy as np


def validate(packet, live):
    """Reject unpaired sampling budgets or a fixture missing its critical graphs."""
    sizes = ([1280, 960], [960, 720]) if live else ([128, 96],)
    if (packet["size"] not in sizes or not packet["ortho"]
            or packet["samples"] != 32 or packet["bounces"] or packet["denoise"]
            or packet["faces"] != 56 or packet["lights"]):
        raise ValueError("Unexpected AO geometry, camera or sample budget")
    records = [node for graph in packet["graphs"] for node in graph]
    ao = [node for node in records if node["type"] == "ambientOcclusion"]
    outputs = set()
    for graph in packet["graphs"]:
        for node in graph:
            for index, output in node["links"].values():
                if graph[index]["type"] == "ambientOcclusion":
                    outputs.add(output)
    if (len(ao) < 12 or outputs != {"color", "ao"}
            or any(node["properties"]["samples"] != 16 for node in ao)
            or not any(node["properties"]["onlyLocal"] for node in ao)
            or not any(node["properties"]["inside"] for node in ao)
            or not any(node.get("inputs", {}).get("normal") == [0, 0, -3] for node in ao)
            or not any({"normal", "distance"} <= node["links"].keys() for node in ao)
            or not any(node["type"] == "mixSurface" for node in records)):
        raise ValueError("Missing AO signals, mode, normal or closure mixture")


def centers(frame):
    """Average a quarter-unit patch on the receiving sheet of each cell."""
    cell = frame.shape[1] // 4
    radius = cell // 16
    return np.array([frame[y-radius:y+radius, x-radius:x+radius, :3].mean(axis=(0, 1))
                     for y in range(cell // 2, frame.shape[0], cell)
                     for x in range(cell // 2, frame.shape[1], cell)])


def analytic():
    """Integrate the hidden plane and the exposed side of the step under cosine sampling."""
    # A cosine-weighted hemisphere projects to a uniform unit disk. Directions
    # reaching the vertical step are exactly the disk segment beyond the cutoff.
    x = (np.arange(4096) + 0.5) / 4096 * 0.25 - 0.125
    cutoff = (0.25 - x) / 0.5
    step = 0.5 + np.mean(np.arcsin(cutoff) + cutoff * np.sqrt(1 - cutoff**2)) / np.pi
    # On a parallel sheet, visibility is the squared ratio of gap to ray length.
    deep = (0.25 / 0.5)**2
    varying = np.mean((0.25 / (0.5 + x * 0.125))**2)
    tint = np.array([0.8, 0.6, 0.4])
    # A literal zero inherits the world's ten-unit radius. All hidden sheets
    # fit inside this range. Integrate their projected solid angles using the
    # rectangle form factor, independently of the triangle query implementation.
    u = (np.arange(64) + 0.5) / 64 * 0.25 - 0.125
    px, py = np.meshgrid(u - 1, u + 2)
    def corner(dx, dy):
        """Primitive of h² / (pi * (h² + x² + y²)²) at the sheet gap h."""
        sx, sy = np.hypot(dx, 0.25), np.hypot(dy, 0.25)
        return (dx / sx * np.arctan(dy / sx) + dy / sy * np.arctan(dx / sy)) / (2 * np.pi)
    inherited = 1.0
    for i in range(12):
        if i in (0, 4):
            continue
        dx, dy = 2 * (i % 4) - 3 - px, 2 - 2 * (i // 4) - py
        for a in (-1, 1):
            for b in (-1, 1):
                inherited -= a * b * corner(dx + a * 0.875, dy + b * 0.875).mean()
    values = np.repeat([[1, inherited, 1, deep, step, 1, deep, deep, deep, deep, varying, deep]], 3, axis=0).T
    values[8] = deep * np.array([tint[0], 1, tint[2]])
    values[9] = [deep, 0, 1 - deep]
    values[11] = deep * tint
    return values


def compare(root, backend):
    """Keep whole-frame, regional and strict pixel tests independent."""
    live = backend == "EEVEE"
    packet = json.loads((root / "scene.json").read_bytes())
    validate(packet, live)
    host = runpy.run_path(str(Path(__file__).parent / "reference/render.py"))
    host["render"](root, backend)
    width, height = packet["size"]
    shape = height, width, 4
    native = np.fromfile(root / "native.bin", "u1" if live else "<f4").reshape(shape).astype("d")
    reference = np.fromfile(root / "frame.bin", "<f4").reshape(shape).astype("d")
    if not np.isfinite(native).all() or not np.isfinite(reference).all():
        raise ValueError("Nonfinite AO frame")
    if live:
        native /= 255
        reference = np.rint(np.clip(reference, 0, 1) * 255) / 255
    delta = np.abs(native - reference)
    rgb = delta[:, :, :3]
    threshold = 1.000001 / 255 if live else 0.0001
    failures = delta.max(axis=2) > threshold
    measured, control = centers(native), centers(reference)
    region = np.abs(measured - control)
    result = dict(blender=bpy.app.version_string, backend=backend, size=packet["size"],
                  samples=packet["samples"], bounces=packet["bounces"], aoSamples=16,
                  nativeMeans=measured.tolist(), referenceMeans=control.tolist(),
                  rgbMAE=float(rgb.mean()), rgbRMSE=float(np.sqrt((rgb**2).mean())),
                  rgbMaximum=float(rgb.max()), alphaMaximum=float(delta[:, :, 3].max()),
                  regionMaximum=float(region.max()), regionMAE=float(region.mean()),
                  p99=float(np.percentile(rgb, 99)), strictThreshold=threshold,
                  testedPixels=failures.size, strictFailedPixels=int(failures.sum()),
                  strictPassed=not failures.any(), overPointZeroTwo=int((rgb.max(axis=2) > 0.02).sum()))
    if live:
        timings = json.loads((root / "edits.json").read_bytes())
        times = np.array(timings["frames"])
        if (times.shape != (60,) or not np.isfinite(times).all() or times.min() <= 0
                or timings["replacements"] != 30 or timings["rebuilds"]):
            raise ValueError("AO live graph playback or PSO reuse failed")
        result.update(meanFPS=60 / float(times.sum()), p95ms=float(np.percentile(times, 95) * 1000),
                      initialPso=timings["initialPso"], rebuilds=timings["rebuilds"])
        result["realtimePassed"] = result["meanFPS"] >= 60 and result["p95ms"] <= 1000 / 60
    else:
        target = analytic()
        result.update(expected=target.tolist(), oracleMaximum=float(np.abs(measured - target).max()),
                      referenceOracleMaximum=float(np.abs(control - target).max()))
    # EEVEE measures screen-space visibility. The analytic target assumes
    # full access to hidden surfaces and therefore applies to path tracers only.
    result["passed"] = (result["rgbMAE"] < 0.03 and result["regionMaximum"] < 0.04
                        and result["alphaMaximum"] < 1.e-5
                        and (live or max(result["oracleMaximum"], result["referenceOracleMaximum"]) < 0.04))
    (root / "ao.json").write_text(json.dumps(result, indent=2), encoding="utf-8")
    print(root.name, {k: v for k, v in result.items() if not isinstance(v, list)})
    return result["passed"]


if __name__ == "__main__":
    device, *captures = sys.argv[sys.argv.index("--") + 1:]
    if device not in {"CPU", "EEVEE"} or not captures:
        raise ValueError("Expected CPU or EEVEE and at least one AO capture")
    results = [compare(Path(item), device) for item in captures]
    if not all(results):
        raise RuntimeError("Ambient Occlusion comparison failed")
