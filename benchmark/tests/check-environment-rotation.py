"""Compare the complete r187 environment pose sequence and all six native backend pairs."""

import argparse
import itertools
import json
from pathlib import Path

import numpy as np
from PIL import Image


BACKENDS = ("metal", "gles", "vulkan", "d3d12")
POSES = ("identity", "east", "west", "south", "light-only", "sky-only", "pitch", "roll",
         "tilt", "split", "blur", "dark", "no-sky", "restored")


def Read(path):
    """Require the native output size and opaque alpha to prevent hidden background mismatches."""
    with Image.open(path) as image:
        if image.size != (640, 432) or image.format != "PNG":
            raise ValueError(f"Invalid capture dimensions or format in {path}")
        rgba = np.asarray(image.convert("RGBA"), dtype=np.int16)
        if np.any(rgba[:, :, 3] != 255):
            raise ValueError(f"Unexpected transparency in {path}")
        return rgba[:, :, :3]


def Compare(first, second, tolerance):
    """Check whole-frame energy, individual channels and the four receiver centers separately."""
    error = np.abs(first - second)
    centers = [float(error[127:152, x - 12:x + 13].mean()) for x in (95, 245, 395, 545)]
    return {"mean": float(error.mean()), "maximum": int(error.max()),
            "different_pixels": int(np.count_nonzero(np.any(error, axis=2))),
            "receiver_mae": centers,
            "passed": bool(error.mean() <= tolerance and error.max() <= 4 and max(centers) <= 1)}


def Check(directory):
    """Fail closed on missing poses, identical reference views or stale accumulations."""
    reference = (directory / "three" / "poses.txt").read_bytes()
    if tuple(row.split()[0] for row in reference.decode().splitlines()) != POSES:
        raise ValueError("Incomplete or unexpected r187 pose sequence")
    devices = ("three", *BACKENDS)
    for backend in BACKENDS:
        if (directory / backend / "poses.txt").read_bytes() != reference:
            raise ValueError(f"Pose inputs differ on {backend}")
    results = {}
    failures = []
    initial = {}
    for name in POSES:
        frames = {device: Read(directory / device / (name + ".png")) for device in devices}
        if name == "identity":
            initial = frames
        elif name == "restored":
            for device in devices:
                if not np.array_equal(frames[device], initial[device]):
                    failures.append(f"{device} did not restore the original frame")
        elif np.array_equal(frames["three"], initial["three"]):
            raise ValueError(f"The reference did not respond to {name}")
        results[name] = {}
        for first, second in itertools.combinations(devices, 2):
            key = first + "-" + second
            comparison = Compare(frames[first], frames[second], 0.35 if first == "three" else 0.01)
            results[name][key] = comparison
            if not comparison["passed"]:
                failures.append(f"{name} {key}")
    report = {"units": "RGB8", "poses": results, "failures": failures, "passed": not failures}
    (directory / "rotation.json").write_text(json.dumps(report, indent=2) + "\n")
    print(f"{len(POSES)} poses, {len(BACKENDS)} devices, {len(failures)} failures")
    return not failures


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path)
    raise SystemExit(0 if Check(parser.parse_args().directory) else 1)
