"""Check independent IBL and sky rotation against r187 and between native rendering devices."""

import argparse
import itertools
import json
from pathlib import Path

import numpy as np
from PIL import Image


BACKENDS = ("metal", "gles", "vulkan", "d3d12")
TRACERS = ("trace-cpu", "trace-metal-native", "trace-metal-compute", "trace-vulkan-compute",
           "trace-vulkan-native", "trace-cuda", "trace-directx")
POSES = ("identity", "east", "west", "south", "light-only", "sky-only", "pitch", "roll",
         "tilt", "split", "blur", "dark", "no-sky", "order-xyz", "order-xzy", "order-yxz",
         "order-yzx", "order-zxy", "order-zyx", "pole", "axis", "quaternion", "reorder",
         "restored")
# Stay well inside each plane so stochastic primary samples never touch the silhouette.
RECEIVERS = tuple(np.s_[127:152, x - 12:x + 13] for x in (95, 245, 395, 545))
SKY = np.s_[:42, :]


def Read(path):
    """Require the native output size and opaque alpha to prevent hidden background mismatches."""
    with Image.open(path) as image:
        if image.size != (640, 432) or image.format != "PNG":
            raise ValueError(f"Invalid capture dimensions or format in {path}")
        rgba = np.asarray(image.convert("RGBA"), dtype=np.int16)
        if np.any(rgba[:, :, 3] != 255):
            raise ValueError(f"Unexpected transparency in {path}")
        return rgba[:, :, :3]


def Compare(first, second, reference, tracing, hdr):
    """Use the sky and mirror to test orientation independently of diffuse path noise."""
    error = np.abs(first - second)
    centers = [float(error[region].mean()) for region in RECEIVERS]
    sky = float(error[SKY].mean())
    mean = float(error.mean())
    peak = int(error.max())
    if tracing and reference:
        # A path tracer resolves inter-reflections and pixel coverage not present in the raster
        # reference. The smooth directional signal is the strict test for mirror orientation.
        # A real HDR map also has narrow emitters, where sampling and PMREM differ substantially.
        passed = sky <= 0.35 and centers[1] <= (16 if hdr else 1)
    elif tracing:
        # Identical seeds allow a strong same-integrator check. A single changed ray at a
        # silhouette can hit an arbitrarily bright emitter, so compare area averages.
        passed = mean <= 0.01 and sky <= 0.01 and max(centers) <= 0.1
    else:
        # Preserve the original channel limit on the analytic map. For real HDR sources the
        # sharpest texels depend on mip footprint and half-float rounding across the drivers.
        passed = (mean <= (0.35 if reference else 0.01) and sky <= 0.35 and
                  max(centers) <= 1 and (hdr or peak <= 4))
    return {"mean": mean, "maximum": peak, "sky_mae": sky, "receiver_mae": centers,
            "different_pixels": int(np.count_nonzero(np.any(error, axis=2))), "passed": passed}


def VerifyEdit(name, frame, initial, tilted):
    """Check that a pose affected only its intended target, including history invalidation."""
    if name == "restored":
        return np.array_equal(frame, initial)
    if name == "reorder":
        return np.abs(frame - tilted).mean() <= 0.01
    if name == "light-only":
        return (np.array_equal(frame[SKY], initial[SKY]) and
                not np.array_equal(frame[RECEIVERS[1]], initial[RECEIVERS[1]]))
    if name == "sky-only":
        return (not np.array_equal(frame[SKY], initial[SKY]) and
                all(np.array_equal(frame[box], initial[box]) for box in RECEIVERS))
    return name == "identity" or not np.array_equal(frame, initial)


def Check(directory, backends=BACKENDS, tracers=(), hdr=False):
    """Fail closed on missing inputs, duplicate devices, stale frames and mismatched rotations."""
    reference = (directory / "three" / "poses.txt").read_bytes()
    if tuple(row.split()[0] for row in reference.decode().splitlines()) != POSES:
        raise ValueError("Incomplete or unexpected r187 pose sequence")
    devices = ("three", *backends, *tracers)
    if len(set(devices)) != len(devices):
        raise ValueError("Duplicate backend request")
    for backend in devices[1:]:
        if (directory / backend / "poses.txt").read_bytes() != reference:
            raise ValueError(f"Pose inputs differ on {backend}")
    results = {}
    failures = []
    initial = {}
    tilted = {}
    for name in POSES:
        frames = {device: Read(directory / device / (name + ".png")) for device in devices}
        if name == "identity":
            initial = frames
        elif name == "tilt":
            tilted = frames
        for device, frame in frames.items():
            if not VerifyEdit(name, frame, initial[device], tilted.get(device)):
                failures.append(f"{device} violated the {name} invariant")
        results[name] = {}
        # Use the same browser reference for both pipelines, then compare each family internally.
        for group in (backends, tracers):
            for first, second in itertools.combinations(("three", *group), 2):
                key = first + "-" + second
                comparison = Compare(frames[first], frames[second], first == "three",
                                     second in tracers, hdr)
                results[name][key] = comparison
                if not comparison["passed"]:
                    failures.append(f"{name} {key}")
    report = {"units": "RGB8", "hdr": hdr, "backends": backends, "tracers": tracers,
              "poses": results, "failures": failures, "passed": not failures}
    (directory / "rotation.json").write_text(json.dumps(report, indent=2) + "\n")
    print(f"{len(POSES)} poses, {len(backends)} raster, {len(tracers)} tracer, "
          f"{len(failures)} failures")
    for failure in failures:
        print(failure)
    return not failures


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path)
    parser.add_argument("--backends", nargs="+", choices=BACKENDS, default=BACKENDS)
    parser.add_argument("--tracers", nargs="+", choices=TRACERS, default=())
    parser.add_argument("--hdr", action="store_true", help="Compare the real HDR capture set")
    args = parser.parse_args()
    raise SystemExit(0 if Check(args.directory, args.backends, args.tracers, args.hdr) else 1)
