"""Reconstruct the measured playback graph in EEVEE and check complete RGBA8 frames."""

import json
from pathlib import Path
import runpy
import sys

import bpy
import numpy as np


def measure(actual, reference):
    """Keep all pixels and distinguish a one-code difference from a different closure."""
    delta = np.abs(reference.astype(np.int16) - actual.astype(np.int16))
    y, x, _ = np.unravel_index(delta.argmax(), delta.shape)
    changed = delta.max(axis=2)
    return dict(maxCode=int(changed.max()), meanCode=float(delta.mean()),
                changed=int(np.count_nonzero(changed)), aboveOne=int(np.count_nonzero(changed > 1)),
                pixels=int(changed.size), worstPixel=[int(x), int(y)],
                rendered=actual[y, x].tolist(), reference=reference[y, x].tolist())


def compare(root, backends):
    """Render each identical graph just once per frame and reference normal precision."""
    renderer = runpy.run_path(str(Path(__file__).with_name("reference") / "render.py"))
    results = []
    for mode in ("forward", "spatial"):
        for label in ("initial", "middle", "final"):
            base = root / backends[0] / mode / label
            packet = json.loads((base / "scene.json").read_text(encoding="utf-8"))
            if (packet["size"] != [1280, 720] or packet["samples"] != 1 or
                    len(packet["lights"]) != 1 or not packet["graphs"]):
                raise ValueError("Expected one full-size playback graph with one directional light")
            for backend in backends[1:]:
                other = root / backend / mode / label
                for filename in ("scene.json", "scene.bin"):
                    if (base / filename).read_bytes() != (other / filename).read_bytes():
                        raise ValueError(f"Playback packets differ for {backend} {mode} {label}")
            for quality in (False, True):
                renderer["render"](base, "EEVEE", high_quality_normals=quality)
                data = np.fromfile(base / "frame.bin", "<f4").reshape(720, 1280, 4)
                if not np.isfinite(data).all() or np.ptp(data[..., :3]) < 0.05:
                    raise ValueError("Invalid EEVEE output")
                codes = np.rint(np.clip(data, 0, 1) * 255).astype(np.uint8)
                codes.tofile(base / ("high.rgba" if quality else "default.rgba"))
                for backend in backends:
                    source = root / backend / mode / f"{label}.rgba"
                    image = np.fromfile(source, np.uint8).reshape(codes.shape)
                    result = measure(image, codes)
                    results.append(dict(engine=bpy.app.version_string, backend=backend, preset=mode,
                                        label=label, highQualityNormals=quality, **result))
                    print(backend, mode, label, "HQ" if quality else "default",
                          result["changed"], "different pixels,", result["maxCode"], "peak", flush=True)
    (root / "eevee.json").write_text(json.dumps(results, allow_nan=False, indent=2), encoding="utf-8")


if __name__ == "__main__":
    output, *drivers = sys.argv[sys.argv.index("--") + 1:]
    compare(Path(output), drivers)
