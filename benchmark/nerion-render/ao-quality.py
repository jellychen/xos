"""Compare timed AO sweeps against one independent high-sample Cycles CPU render."""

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
    """Read a scene or measurement from its capture directory."""
    return json.loads(path.read_bytes())


def image(path):
    """Require a complete, finite, opaque linear frame."""
    pixels = np.fromfile(path, "<f4").reshape(384, 512, 4).astype("d")
    if not np.isfinite(pixels).all() or np.any(pixels[:, :, 3] != 1):
        raise ValueError(f"Invalid AO frame in {path}")
    return pixels[:, :, :3]


def error(candidate, reference):
    """Measure both average and local errors without masking silhouettes."""
    diff = np.abs(candidate - reference)
    return dict(mae=float(diff.mean()), rmse=float(np.sqrt(np.mean(diff**2))),
                p99=float(np.percentile(diff, 99)), peak=float(diff.max()))


def median(trials):
    """Verify the full set of warm renders before using its median."""
    if len(trials) != 5 or any(t <= 0 or not math.isfinite(t) for t in trials):
        raise ValueError("Expected five positive finite timings")
    return statistics.median(trials)


def control(source, destination, samples):
    """Reconstruct the source on the CPU with a different seed and more samples."""
    packet = read(source / "scene.json")
    if (packet["size"] != [512, 384] or packet["samples"] != 32 or packet["bounces"]
            or packet["denoise"] or samples <= packet["samples"]
            or not any(n["type"] == "ambientOcclusion" for g in packet["graphs"] for n in g)):
        raise ValueError("Expected an undenoised AO baseline and a larger reference budget")
    # The capture directory is exclusive. Never overwrite a measured scene.
    destination.mkdir()
    updated = dict(packet, samples=samples, seed=(packet["seed"] ^ 0x56A24C3D) & 0x7fffffff)
    (destination / "scene.json").write_text(json.dumps(updated), encoding="utf-8")
    shutil.copyfile(source / "scene.bin", destination / "scene.bin")
    host = runpy.run_path(str(Path(__file__).parent / "reference/render.py"))
    host["render"](destination, "CPU")
    return packet, (source / "scene.bin").read_bytes(), image(destination / "frame.bin")


def evaluate(series, packet, geometry, truth):
    """Record speed ratios and explicitly mark any loss at the tested error thresholds."""
    baseline = series[0]
    timing = read(baseline / "metrics.json")
    if (read(baseline / "scene.json") != packet or timing["size"] != packet["size"]
            or timing["samples"] != packet["samples"] or timing["bounces"] != packet["bounces"]
            or median(timing["trials"]) != timing["cycles"]):
        raise ValueError("Inconsistent Cycles control")
    device = timing["nativeMeasurements"]
    target = error(image(baseline / "frame.bin"), truth)
    results = []
    for item in series:
        scene = read(item / "scene.json")
        run = read(item / "native-trials.json")
        spp = scene["samples"]
        if (not 0 < spp <= packet["samples"] or scene != dict(packet, samples=spp)
                or (item / "scene.bin").read_bytes() != geometry
                or run["device"] != device["device"] or run["gpuIntegration"] != device["gpuIntegration"]
                or run["paths"] != 512 * 384 * spp or run["median"] != median(run["trials"])):
            raise ValueError(f"Mismatched sample budget, scene or device in {item}")
        measured = error(image(item / "native.bin"), truth)
        results.append(dict(samples=spp, error=measured, seconds=run["median"],
                            ratio=timing["cycles"] / run["median"],
                            withinAverage=all(measured[k] <= target[k] for k in ("mae", "rmse")),
                            withinAll=all(measured[k] <= target[k] for k in target)))
    return dict(backend=timing["backend"], cycles=target, seconds=timing["cycles"],
                results=sorted(results, key=lambda row: row["samples"]))


def main(arguments):
    """Accept each backend's baseline from compare.py followed by smaller native captures."""
    parser = argparse.ArgumentParser()
    parser.add_argument("destination", type=Path)
    parser.add_argument("--samples", type=int, default=512)
    parser.add_argument("--series", nargs="+", action="append", required=True, type=Path)
    args = parser.parse_args(arguments)
    shared = control(args.series[0][0], args.destination, args.samples)
    report = dict(referenceSamples=args.samples,
                  comparisons=[evaluate(group, *shared) for group in args.series])
    (args.destination / "quality.json").write_text(json.dumps(report, indent=2), encoding="utf-8")
    for comparison in report["comparisons"]:
        print(comparison["backend"], "SPP meeting all four error bounds",
              [row["samples"] for row in comparison["results"] if row["withinAll"]])


if __name__ == "__main__":
    main(sys.argv[sys.argv.index("--") + 1:])
