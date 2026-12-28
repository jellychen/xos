"""Compare signed Bevel normals and lit surfaces to independent Blender renders."""

import json
from pathlib import Path
import runpy
import sys

import bpy
import numpy as np


PANELS = ("zero radius", "rounded box", "custom normal", "UV radius", "separate object",
          "negative radius", "Mix Shader", "Fresnel", "diffuse control", "rounded diffuse",
          "layered normal", "edited normal")


def validate(scene, live):
    """Reject incomplete fixtures, disconnected normal inputs and incorrect sample budgets."""
    graphs = scene["graphs"]
    if (scene["size"] != [96, 72] or not scene["ortho"] or scene["bounces"] or scene["denoise"]
            or scene["samples"] != (1 if live else 64) or scene["faces"] != 146
            or len(graphs) != len(PANELS) or len(scene["lights"]) != 1):
        raise ValueError("Incorrect Bevel geometry, lighting or sampling budget")
    queries = [[n for n in graph if n["type"] == "bevel"] for graph in graphs]
    if any(len(nodes) != int(i != 8) for i, nodes in enumerate(queries)):
        raise ValueError("Missing Bevel node or unmodified diffuse control")
    for i, nodes in enumerate(queries):
        if nodes and nodes[0]["properties"]["samples"] != {0: 4, 5: 2}.get(i, 16):
            raise ValueError(f"Changed probe count in {PANELS[i]}")
    linked = queries[3][0]["links"]
    if (queries[0][0]["inputs"]["radius"] != 0 or queries[5][0]["inputs"]["radius"] >= 0
            or graphs[3][linked["normal"][0]]["type"] != "geometry"
            or graphs[3][linked["radius"][0]]["type"] != "math"):
        raise ValueError("Lost a radius boundary or an authored socket")
    for i, source in ((9, "bevel"), (10, "vectorMath"), (11, "bevel")):
        diffuse = next(n for n in graphs[i] if n["type"] == "diffuse")
        if graphs[i][diffuse["links"]["normal"][0]]["type"] != source:
            raise ValueError(f"Lost signed normal in {PANELS[i]}")


def tile(image, i):
    """Select the entire tile, including the silhouette and adjacent background."""
    y, x = divmod(i, 4)
    return image[24*y:24*y+24, 24*x:24*x+24, :3]


def check_edges(image, live):
    """Require rounded left and right edges on paths and a flat viewport control."""
    edge = tile(image, 1)
    signed = float(edge[6:18, 20, 0].mean() - edge[6:18, 3, 0].mean())
    lit = tile(image, 9)
    contrast = float(lit[6:18, 20, 0].mean() - lit[6:18, 3, 0].mean())
    tilted = float(tile(image, 11)[10:14, 10:14, 0].mean())
    flat = float(tile(image, 8)[10:14, 10:14, 0].mean())
    shape = (abs(signed) <= 1/255 and abs(contrast) <= 1/255 if live
             else signed > 0.4 and contrast > 0.15)
    return dict(signedContrast=signed, diffuseContrast=contrast, normalGain=tilted-flat,
                passed=bool(shape and tilted-flat > 0.07))


def compare(root, backend):
    """Keep both strict pixel counts and the statistical gates for stochastic samples."""
    live = backend == "EEVEE"
    packet = json.loads((root / "scene.json").read_bytes())
    validate(packet, live)
    worker = runpy.run_path(str(Path(__file__).parent / "reference/render.py"))
    worker["render"](root, backend)
    shape = (72, 96, 4)
    native = np.fromfile(root / "native.bin", "u1" if live else "<f4").reshape(shape).astype("d")
    reference = np.fromfile(root / "frame.bin", "<f4").reshape(shape).astype("d")
    if not np.isfinite(native).all() or not np.isfinite(reference).all():
        raise ValueError("Nonfinite Bevel output")
    if live:
        native /= 255
        reference = np.rint(np.clip(reference, 0, 1) * 255) / 255
    controls = [check_edges(image, live) for image in (native, reference)]
    delta = np.abs(native - reference)
    rgb = delta[:, :, :3]
    strict = 0 if live else 1e-4
    panels = []
    for i, name in enumerate(PANELS):
        diff = tile(delta, i)
        y, x, _ = np.unravel_index(diff.argmax(), diff.shape)
        y, x = int(y + i//4*24), int(x + i%4*24)
        mean = float(np.abs((tile(native, i)-tile(reference, i)).mean(axis=(0, 1))).max())
        # The planar and disabled probes have analytic, deterministic colors.
        # Active neighborhoods use different scrambled sample sequences.
        deterministic = i in (0, 4, 5)
        passed = (diff.max() == 0 if live else diff.max() <= strict if deterministic
                  else diff.mean() < 0.006 and mean < 0.003 and diff.max() < 0.08)
        panels.append(dict(name=name, maximum=float(diff.max()), rgbMAE=float(diff.mean()),
                           meanChannelError=mean, passed=bool(passed), worstPixel=[x, y],
                           native=native[y, x].tolist(), reference=reference[y, x].tolist()))
    failures = int((delta.max(axis=2) > strict).sum())
    passed = (all(p["passed"] for p in panels + controls) and delta[:, :, 3].max() <= strict
              and (live or (rgb.mean() < 0.002 and np.quantile(rgb, 0.99) < 0.025)))
    result = dict(blender=bpy.app.version_string, backend=backend, samples=packet["samples"],
                  pixels=72*96, strictThreshold=strict, strictFailedPixels=failures,
                  strictPassed=not failures, maximum=float(delta.max()), rgbMAE=float(rgb.mean()),
                  rgbRMSE=float(np.sqrt((rgb**2).mean())), p99=float(np.quantile(rgb, 0.99)),
                  controls=controls, panels=panels, passed=bool(passed))
    (root / "bevel.json").write_text(json.dumps(result, indent=2, allow_nan=False), encoding="utf-8")
    print(root.name, {k: v for k, v in result.items() if k not in ("controls", "panels")})
    for item in panels + controls:
        if not item["passed"]:
            print(item)
    return result["passed"]


if __name__ == "__main__":
    engine, *captures = sys.argv[sys.argv.index("--") + 1:]
    if engine not in {"CPU", "EEVEE"} or not captures:
        raise ValueError("Expected CPU or EEVEE followed by capture directories")
    if not all([compare(Path(path), engine) for path in captures]):
        raise RuntimeError("Bevel comparison failed")
