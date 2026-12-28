"""Compare warm native and Cycles timings only after checking their error at higher SPP."""

import argparse
import json
import math
from pathlib import Path
import runpy
import shutil
import statistics
import sys

import numpy as np


def read(path):
    """Load one serialized scene or measurement."""
    return json.loads(path.read_bytes())


def reference(capture, folder, samples, seed=None, *, cpu_control=False):
    """Reconstruct the identical scene with an independent, higher-sample Cycles stream."""
    packet = read(capture / "scene.json")
    if packet["denoise"] or samples <= packet["samples"]:
        raise ValueError("Use undenoised images with more samples than the timed render")
    if seed is None:
        seed = (packet["seed"] ^ 0x56A24C3D) & 0x7fffffff
    if not 0 <= seed <= 0x7fffffff or seed == (packet["seed"] & 0x7fffffff):
        raise ValueError("Choose a different 31-bit Cycles reference seed")
    packet["seed"] = seed
    packet["samples"] = samples
    folder.mkdir(exist_ok=True)
    (folder / "scene.json").write_text(json.dumps(packet), encoding="utf-8")
    shutil.copyfile(capture / "scene.bin", folder / "scene.bin")
    host = runpy.run_path(str(Path(__file__).parent / "reference/render.py"))
    backend = "CPU" if cpu_control else read(capture / "metrics.json")["backend"]
    host["render"](folder, backend)


def validate_thermal_slabs(packet, pixels):
    """Catch an unpaired entrance accumulating emission out to the far plane."""
    graphs = packet["graphs"]
    if len(graphs) != 18 or not all(any(n["type"] == "principledVolume" for n in graph)
                                    for graph in graphs):
        raise ValueError("Expected the 6 by 3 Principled Volume fixture")
    # The left three columns have no scattering. At most two units of 1800 K emission
    # at intensity 0.45 yield less than 0.48 red. Absorption and mixing only reduce it.
    frame = pixels.reshape(360, 640, 4)
    peak = float(np.abs(frame[:, :320, :3]).max())
    blue = float(frame[:, :106, 2].min())
    if peak > 0.48 or blue >= -0.001:
        raise ValueError(f"Invalid signed emission or unbounded slab, peak={peak}, blue={blue}")
    return dict(peak=peak, minimumBlue=blue)


def compare(control, baseline, candidates, *, separate=False, principled=False):
    """Validate scene identity and five-trial timings before comparing image errors."""
    packet = read(baseline / "scene.json")
    truth = read(control / "scene.json")
    metrics = read(baseline / "metrics.json")
    device = (control / "device.txt").read_text(encoding="utf-8").strip()
    baseline_device = (baseline / "device.txt").read_text(encoding="utf-8").strip()
    if not device or (device != "Cycles CPU" and device != baseline_device):
        raise ValueError("Unrecognized reference device")
    if (packet["denoise"] or packet["size"] != [640, 360] or packet["bounces"] != 1
            or truth != dict(packet, samples=truth["samples"], seed=truth["seed"])
            or packet["seed"] == truth["seed"] or truth["samples"] <= packet["samples"]
            or (baseline / "scene.bin").read_bytes() != (control / "scene.bin").read_bytes()
            or metrics["samples"] != packet["samples"] or metrics["size"] != packet["size"]
            or metrics["bounces"] != packet["bounces"] or len(metrics["trials"]) != 5
            or statistics.median(metrics["trials"]) != metrics["cycles"]):
        raise ValueError("Mismatched high-SPP control or baseline")
    size = math.prod(packet["size"])

    def image(path):
        """Read straight, scene-linear floating point RGBA without clipping."""
        pixels = np.fromfile(path, "<f4").reshape(size, 4).astype(np.float64)
        if not np.isfinite(pixels).all() or pixels[:, :3].mean() <= 0:
            raise ValueError(f"Nonfinite or empty frame {path}")
        return pixels

    target = image(control / "frame.bin")

    def error(path):
        """Include every pixel, including all silhouettes and background gaps."""
        pixels = image(path)
        diff = pixels - target
        rgb = np.abs(diff[:, :3])
        peak = rgb.max(axis=1)
        result = dict(mae=float(rgb.mean()), rmse=float(np.sqrt((rgb * rgb).mean())),
                      rgbMaximum=float(peak.max()), alphaMaximum=float(np.abs(diff[:, 3]).max()),
                      overPointZeroTwo=int(np.count_nonzero(peak > 0.02)))
        if principled:
            result["thermal"] = validate_thermal_slabs(packet, pixels)
        return result

    if principled:
        validate_thermal_slabs(packet, target)
    cycles = error(baseline / "frame.bin")
    rows = []
    for folder in (baseline, *candidates):
        scene = read(folder / "scene.json")
        timing = read(folder / "native-trials.json")
        samples = scene["samples"]
        if (scene != dict(packet, samples=samples) or samples >= truth["samples"]
                or (folder / "scene.bin").read_bytes() != (control / "scene.bin").read_bytes()
                or timing["paths"] != samples * size or len(timing["trials"]) != 5
                or any(not math.isfinite(t) or t <= 0 for t in timing["trials"])
                or statistics.median(timing["trials"]) != timing["median"]
                or timing["device"] != metrics["nativeMeasurements"]["device"]
                or timing["gpuIntegration"] != (metrics["backend"] != "CPU")):
            raise ValueError(f"Inconsistent frame or timing in {folder}")
        native = error(folder / "native.bin")
        meets = all(native[key] <= cycles[key] for key in ("mae", "rmse", "alphaMaximum"))
        # A lower mean can still hide isolated, conspicuous missing triangles.
        meets_peak = meets and native["rgbMaximum"] <= cycles["rgbMaximum"]
        rows.append(dict(samples=samples, error=native, seconds=timing["median"],
                         speedup=metrics["cycles"] / timing["median"], meetsError=meets,
                         meetsErrorAndPeak=meets_peak))
    result = dict(controlSamples=truth["samples"], controlSeed=truth["seed"],
                  backend=metrics["backend"], size=packet["size"], controlDevice=device,
                  cycles=dict(samples=packet["samples"], error=cycles, seconds=metrics["cycles"]),
                  native=rows)
    # An independent control leaves the first comparison and all timed inputs untouched.
    output = control if separate else baseline
    (output / "scattering-quality.json").write_text(json.dumps(result, indent=2), encoding="utf-8")
    print(json.dumps(result))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--principled", action="store_true",
                        help="Check the signed and bounded thermal slab columns")
    parser.add_argument("--control-seed", type=int,
                        help="Run another independent reference and keep the report with that frame")
    parser.add_argument("--cpu-control", action="store_true",
                        help="Use a separate Cycles CPU image to check GPU timing candidates")
    parser.add_argument("output", type=Path)
    parser.add_argument("source", type=Path)
    parser.add_argument("samples", type=int)
    parser.add_argument("extra", type=Path, nargs="*")
    args = parser.parse_args(sys.argv[sys.argv.index("--") + 1:])
    reference(args.source, args.output, args.samples, args.control_seed, cpu_control=args.cpu_control)
    compare(args.output, args.source, args.extra, separate=args.control_seed is not None or args.cpu_control,
            principled=args.principled)
