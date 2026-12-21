"""Measure stochastic surface mixing without replacing the single-sample audit."""

import json
from pathlib import Path
import runpy
import shutil
import sys
import tempfile

import bpy
import numpy as np


def measure(probes, size, native, reference):
    """Compare every interior pixel and the mean color of each constant patch."""
    rows = []
    for tile in probes:
        x, y = tile["x"], tile["y"]
        a, b = [image[y+1:y+size-1, x+1:x+size-1] for image in (native, reference)]
        if a.shape != (size-2, size-2, 4) or not np.isfinite([a, b]).all():
            raise ValueError("Invalid surface probe")
        # Preserve the framebuffer precision and region used by the strict audit.
        b = np.rint(np.clip(b, 0, 1) * 255) / 255
        delta = np.abs(a-b)
        rows.append(dict(point=tile["point"], socket=tile["socket"], native=a.mean((0, 1)).tolist(),
                         reference=b.mean((0, 1)).tolist(), maximum=float(delta.max()),
                         mae=float(delta.mean()), pixels=int(delta.shape[0] * delta.shape[1])))
    return rows


def convergence(root):
    """Reuse the material, light and camera packet while varying only EEVEE samples."""
    audit = json.loads((root / "results.json").read_text(encoding="utf-8"))
    packet = json.loads((root / "scene.json").read_text(encoding="utf-8"))
    closures = audit["tiles"][0]["node"] == "closure"
    family = "closure" if closures else "mixSurface"
    probes = [t for t in audit["tiles"] if t["node"] == family]
    if audit["engine"] != "EEVEE" or audit["samples"] != 1 or len(probes) != (64 if closures else 3):
        raise ValueError("Run the single-sample EEVEE audit first")
    width, height = packet["size"]

    def image(path):
        """Read the top-down RGBA32F frame at the original resolution."""
        return np.fromfile(path, "<f4").reshape(height, width, 4).astype(np.float64)

    native = image(root / "native.bin")
    render = runpy.run_path(str(Path(__file__).with_name("reference") / "render.py"))["render"]
    encoding = audit.get("encoding", "linear")
    result = dict(version=bpy.app.version_string, encoding=encoding, samples=[])
    with tempfile.TemporaryDirectory() as folder:
        directory = Path(folder)
        shutil.copyfile(root / "scene.bin", directory / "scene.bin")
        for count in (1, 16, 256):
            if count == 1:
                reference = image(root / "frame.bin")
            else:
                packet["samples"] = count
                (directory / "scene.json").write_text(json.dumps(packet), encoding="utf-8")
                render(directory, "EEVEE")
                reference = image(directory / "frame.bin")
            if encoding == "sRGB":
                rgb = np.maximum(reference[:, :, :3], 0.0)
                reference[:, :, :3] = np.where(rgb <= 0.0031308, 12.92 * rgb,
                                               1.055 * np.power(rgb, 1 / 2.4) - 0.055)
            rows = measure(probes, audit["tileSize"], native, reference)
            maximum = max(r["maximum"] for r in rows)
            mae = sum(r["mae"] for r in rows) / len(rows)
            result["samples"].append(dict(spp=count, maximum=maximum, mae=mae, patches=rows))
            print(f"EEVEE {family} {count} spp RGBA max {maximum:.7f} MAE {mae:.7f}", flush=True)
    (root / "mix-convergence.json").write_text(json.dumps(result, indent=2), encoding="utf-8")


if __name__ == "__main__":
    convergence(Path(sys.argv[sys.argv.index("--") + 1]))
