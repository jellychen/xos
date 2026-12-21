"""Measure Cycles light-selection variance on strict coplanar closure and group fixtures."""

import json
from pathlib import Path
import runpy
import sys

import bpy
import numpy as np


def measure(root):
    """Keep normal MIS enabled, changing only the seed and path count."""
    packet = json.loads((root / "scene.json").read_text(encoding="utf-8"))
    audit = json.loads((root / "results.json").read_text(encoding="utf-8"))
    if (audit["engine"] != "Cycles" or "directControl" not in audit or packet["bounces"] or
            packet["environment"] or len(packet["lights"]) != 1 or
            packet["lights"][0]["distance"] >= 0 or (root / "audit.json").exists()):
        raise ValueError("Expected the unmodified sun-only Cycles closure audit")
    width, height = packet["size"]
    shape = (height, width, 4)

    def load(name):
        frame = np.fromfile(root / name, "<f4").reshape(shape)
        if not np.isfinite(frame).all():
            raise ValueError(f"Invalid frame {name}")
        return frame[..., :3].astype(np.float64)

    native = load("native.bin")
    direct = load("direct.bin")
    worker = runpy.run_path(str(Path(__file__).with_name("reference") / "render.py"))
    bpy.ops.wm.read_factory_settings(use_empty=True)
    scene = bpy.context.scene
    worker["configure"](scene, packet, "CPU")
    worker["camera"](scene, packet)
    worker["light"](scene, packet["lights"][0])
    with (root / "scene.bin").open("rb") as stream:
        worker["geometry"](scene, packet, stream)
    if any(abs((obj.matrix_world @ v.co).z) > 1e-6 for obj in scene.objects
           if obj.type == "MESH" for v in obj.data.vertices):
        raise ValueError("Control assumes every face is coplanar")
    seeds = [(packet["seed"] + 7919 * i) & 0x7fffffff for i in range(4)]
    result = dict(version=bpy.app.version_string, seeds=seeds, samples=[],
                  nativeDirectMaximum=float(np.abs(native-direct).max()),
                  strictReference=audit["summary"])
    # The group grid has four mixed surfaces and sixty mostly emissive controls.
    # Track these surfaces separately to avoid diluting their error in the full frame.
    mask = np.zeros((height, width), dtype=bool)
    size = audit["tileSize"]
    for tile in audit["tiles"]:
        if tile["node"] == "group" and tile["socket"] == "surface":
            x, y = tile["x"], tile["y"]
            mask[y:y+size, x:x+size] = True
    if audit["tiles"][0]["node"] == "group" and mask.sum() != 4 * size * size:
        raise ValueError("Expected four mixed-surface tiles")
    for count in (128, 1024, 4096):
        frames = []
        scene.cycles.samples = count
        for seed in seeds:
            scene.cycles.seed = seed
            if scene.cycles.samples != count or scene.cycles.seed != seed:
                raise RuntimeError("Reference settings were clamped")
            # Use a separate basename so the audited frame and control remain intact.
            worker["capture"](scene, packet, root / "convergence")
            frames.append(load("convergence.bin"))
        stack = np.stack(frames)
        mean = stack.mean(axis=0)
        error = stack - native
        row = dict(spp=count, rmse=float(np.sqrt(np.mean(error**2))),
                   averageSignedError=error.mean(axis=(0, 1, 2)).tolist(),
                   seedDeviation=float(np.sqrt(stack.var(axis=0, ddof=1).mean())),
                   seedMeanMaximum=float(np.abs(mean-native).max()),
                   directRmse=float(np.sqrt(np.mean((stack-direct)**2))))
        if mask.any():
            row["surfaceRmse"] = float(np.sqrt(np.mean(error[:, mask] ** 2)))
            row["surfaceSeedDeviation"] = float(np.sqrt(stack[:, mask].var(axis=0, ddof=1).mean()))
        print("Closure convergence", row, flush=True)
        result["samples"].append(row)
    (root / "closure-convergence.json").write_text(
        json.dumps(result, indent=2, allow_nan=False) + "\n", encoding="utf-8")


if __name__ == "__main__":
    measure(Path(sys.argv[sys.argv.index("--") + 1]))
