"""Compare three live Generated sky frames against Blender Cycles or EEVEE."""

import json
from pathlib import Path
import runpy
import sys

import bpy
import numpy as np


PHASES = (0.0, 0.5, 1.0)


def daylight_scene(host, scene):
    """Match DaylightScene's local bounds, triangle order and implicit Generated input."""
    mesh = bpy.data.meshes.new("Daylight")
    mesh.from_pydata([(-2, 1.25, 0), (2, 1.25, 0), (-2, -1.25, 0), (2, -1.25, 0)],
                     [], [(0, 2, 1), (2, 3, 1)])
    mesh.update()
    host["attach"](scene, mesh)
    material = host["material"]()
    mesh.materials.append(material)
    tree = material.node_tree
    sky = tree.nodes.new("ShaderNodeTexSky")
    sky.sky_type = "PREETHAM"
    emission = tree.nodes.new("ShaderNodeEmission")
    emission.inputs["Strength"].default_value = 0.25
    tree.links.new(sky.outputs["Color"], emission.inputs["Color"])
    output = tree.nodes.new("ShaderNodeOutputMaterial")
    tree.links.new(emission.outputs[0], output.inputs["Surface"])
    return sky


def capture(folder, mode, packet):
    """Edit a single sky and preserve each full-precision, top-down reference frame."""
    host = runpy.run_path(str(Path(__file__).parent / "reference" / "render.py"))
    bpy.ops.wm.read_factory_settings(use_empty=True)
    scene = bpy.context.scene
    device = host["configure"](scene, packet, mode)
    host["camera"](scene, packet)
    sky = daylight_scene(host, scene)
    width, height = packet["size"]
    frames = []
    for index, phase in enumerate(PHASES):
        # The authored vector is float32. Freeze normalizes it in double precision.
        sun = np.array([0.6 * phase, -0.3 * phase, 1], dtype="<f4").astype(np.float64)
        sky.sun_direction = (sun / np.linalg.norm(sun)).tolist()
        sky.turbidity = 2.2 + phase * 2
        destination = folder / f"phase-{index}"
        host["capture"](scene, packet, destination)
        frame = np.fromfile(destination.with_suffix(".bin"), "<f4").reshape(height, width, 4)
        if not np.isfinite(frame).all():
            raise ValueError(f"Nonfinite Blender frame at phase {phase}")
        if mode == "EEVEE":
            frame = np.rint(np.clip(frame, 0, 1) * 255).astype(np.uint8)
        if frames and np.array_equal(frame, frames[-1]):
            raise ValueError(f"Blender daylight edit had no effect at phase {phase}")
        frames.append(frame)
    return device, np.stack(frames)


def metrics(error, scale, failed):
    """Report absolute linear errors across all RGBA values and each channel separately."""
    channels = error.reshape(-1, 4)
    return dict(maximum=float(error.max() / scale), mean=float(error.mean() / scale),
                p99=float(np.percentile(error, 99) / scale),
                channelMaximum=(channels.max(axis=0) / scale).tolist(),
                channelMean=(channels.mean(axis=0) / scale).tolist(),
                channelP99=(np.percentile(channels, 99, axis=0) / scale).tolist(),
                testedPixels=failed.size, failedPixels=int(failed.sum()),
                passed=not failed.any())


def compare(path, reference, folder, index):
    """Retain every failing pixel, including borders and isolated outliers."""
    native = np.fromfile(path, reference.dtype).reshape(reference.shape)
    if not np.isfinite(native).all():
        raise ValueError(f"Nonfinite daylight frame in {path}")

    # Compare integer code differences before normalization. One code of error
    # is allowed even when the two normalized values round in opposite directions.
    realtime = reference.dtype == np.uint8
    scale = 255 if realtime else 1
    error = np.abs(native.astype(np.int16 if realtime else np.float64) - reference)
    failed = error.max(axis=-1) > (1 if realtime else 1e-4)
    result = metrics(error, scale, failed)
    result.update(backend=path.stem, source=str(path), frames=[])
    for i, phase in enumerate(PHASES):
        frame = metrics(error[i], scale, failed[i])
        y, x, channel = map(int, np.unravel_index(error[i].argmax(), error[i].shape))
        frame.update(phase=phase, worstPixel=[x, y], channel="RGBA"[channel],
                     native=(native[i, y, x] / scale).tolist(),
                     reference=(reference[i, y, x] / scale).tolist())
        result["frames"].append(frame)
    if not result["passed"]:
        # Store sparse coordinates and unmodified RGBA values in their original formats.
        frame, y, x = np.nonzero(failed)
        result["failures"] = f"failures-{index}.npz"
        np.savez_compressed(folder / result["failures"], frame=frame, x=x, y=y,
                            native=native[failed], reference=reference[failed])
    return result


def audit(mode, folder, paths):
    """Render once for all supplied backends and write the report before failing the audit."""
    if mode not in ("CPU", "EEVEE") or not paths:
        raise ValueError("Expected -- CPU|EEVEE output-directory backend.bin [backend.bin ...]")
    realtime = mode == "EEVEE"
    packet = dict(size=[1280, 720] if realtime else [128, 72], threads=2,
                  samples=1 if realtime else 4, seed=1, bounces=1, glossy=0, denoise=False,
                  ortho=True, bounds=[-16 / 9, 16 / 9, -1, 1], near=0.1, far=20,
                  eye=[0, 0, 4], right=[1, 0, 0], up=[0, 1, 0], forward=[0, 0, -1])
    expected = len(PHASES) * packet["size"][0] * packet["size"][1] * (4 if realtime else 16)
    for path in paths:
        if path.stat().st_size != expected:
            raise ValueError(f"Expected {expected} bytes for three {mode} frames in {path}")
    (folder / "reference").mkdir(parents=True, exist_ok=True)
    device, reference = capture(folder / "reference", mode, packet)
    reference.tofile(folder / "reference" / "frames.bin")
    groups = [compare(path, reference, folder, i) for i, path in enumerate(paths)]
    engine = "EEVEE" if realtime else "Cycles"
    report = dict(engine=engine, version=bpy.app.version_string, device=device,
                  size=packet["size"], samples=packet["samples"], seed=packet["seed"],
                  bounces=packet["bounces"] if not realtime else None, phases=PHASES,
                  reference="reference/frames.bin", format="RGBA8_UNORM" if realtime else "RGBA32F",
                  threshold=1 / 255 if realtime else 1e-4, backends=groups,
                  passed=all(group["passed"] for group in groups))
    (folder / "results.json").write_text(json.dumps(report, indent=2, allow_nan=False),
                                         encoding="utf-8")
    for group in groups:
        print(f"{engine} daylight {group['backend']} RGBA max {group['maximum']:.7g}, "
              f"mean {group['mean']:.7g}, p99 {group['p99']:.7g}, "
              f"{group['failedPixels']}/{group['testedPixels']} pixels failed", flush=True)
    if not report["passed"]:
        raise RuntimeError("Daylight comparison exceeded the reference threshold")


if __name__ == "__main__":
    backend, directory, *files = sys.argv[sys.argv.index("--") + 1:]
    audit(backend, Path(directory).resolve(), [Path(file).resolve() for file in files])
