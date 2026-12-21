"""Measure runtime graph edits with matched outputs and isolated screen-lighting controls."""

import argparse
from collections import Counter
import hashlib
import json
import math
import os
from pathlib import Path
import re
import statistics
import subprocess
import sys

from verify import build, reference


PRESETS = ("forward", "spatial", "legacy", "display", "msaa", "indirect", "reflection", "occlusion")
SNAPSHOTS = ("initial", "middle", "final")
BACKENDS = ("metal", "dawn", "vulkan", "gles", "dx12")
WIDTH, HEIGHT = 1280, 720


def frame(folder, label):
    """Read exactly one full top-down RGBA8 capture outside the timed region."""
    pixels = (folder / f"{label}.rgba").read_bytes()
    if len(pixels) != WIDTH * HEIGHT * 4:
        raise ValueError(f"Invalid framebuffer size in {folder}")
    return pixels


def capture(executable, root, backend, preset, angle):
    """Start a fresh device and time both submission paths after the initial draw."""
    folder = root / backend / preset
    folder.mkdir(parents=True, exist_ok=True)
    for label in SNAPSHOTS:
        (folder / f"{label}.rgba").unlink(missing_ok=True)
    command = [executable, "--playback-study", backend, preset, folder]
    if backend == "gles" and angle:
        command.append(angle)
    output = subprocess.check_output(command, text=True)
    match = re.search(r"^Playback (\w+) 60 (\S+) (\S+) (\d+) (\d+) (.+)$", output, re.MULTILINE)
    if not match or match[1] != preset:
        raise ValueError(f"Missing {backend} {preset} measurement in {output}")
    elapsed, completed = map(float, match.group(2, 3))
    if not all(t > 0 and math.isfinite(t) for t in (elapsed, completed)):
        raise ValueError("Invalid elapsed time")
    digests = {key: hashlib.sha256(frame(folder, key)).hexdigest() for key in SNAPSHOTS}
    if len(set(digests.values())) != len(SNAPSHOTS):
        raise ValueError(f"Stale image during {backend} {preset}")
    print(f"{backend} {preset} {elapsed:.3f} ms with readback, "
          f"{completed:.3f} ms without readback", flush=True)
    return dict(readbackMs=elapsed, completionMs=completed, builds=int(match[4]),
                prebuilt=int(match[5]), driver=match[6], hashes=digests)


def compare(first, second):
    """Compare every byte of three frames, recording differing pixels and peak code error."""
    changed = maximum = total = 0
    for key in SNAPSHOTS:
        a, b = frame(first, key), frame(second, key)
        if a == b:
            continue
        # Count color pairs once on large constant-shading regions.
        pairs = Counter(zip(memoryview(a).cast("I"), memoryview(b).cast("I")))
        for (left, right), count in pairs.items():
            if left == right:
                continue
            changed += count
            delta = [abs((left >> i & 255) - (right >> i & 255)) for i in (0, 8, 16, 24)]
            maximum = max(maximum, max(delta))
            total += count * sum(delta)
    count = WIDTH * HEIGHT * len(SNAPSHOTS)
    return dict(pixels=count, changed=changed, maxCode=maximum, meanCode=total / (4 * count))


def summarize(folders):
    """Join independent native builds using the first backend as the image reference."""
    summaries = []
    for backend, root in folders.items():
        for preset in PRESETS:
            folder = root / backend / preset
            path = folder / "runs.json"
            if not path.exists():
                continue
            runs = json.loads(path.read_text(encoding="utf-8"))
            if not runs or len({r["driver"] for r in runs}) != 1:
                raise ValueError(f"Missing runs or mismatched devices in {folder}")
            for key in SNAPSHOTS:
                if hashlib.sha256(frame(folder, key)).hexdigest() != runs[-1]["hashes"][key]:
                    raise ValueError(f"Unrelated framebuffer in {folder}")
            elapsed = statistics.median(r["readbackMs"] for r in runs)
            completed = statistics.median(r["completionMs"] for r in runs)
            entry = dict(backend=backend, preset=preset, driver=runs[-1]["driver"],
                         msaa=4 if preset == "msaa" or (preset == "legacy" and backend == "dawn") else 1,
                         transfer="sRGB" if preset == "display" or (preset == "legacy" and backend == "dawn")
                         else "linear", frames=60, runs=runs, readbackMs=elapsed,
                         completionMs=completed, fps=1000 / elapsed,
                         stable=all(r["hashes"] == runs[-1]["hashes"] for r in runs))
            # Never compare a legacy linear readback to an sRGB image.
            if preset in ("forward", "spatial", "display", "msaa"):
                other = next(iter(folders))
                entry["comparison"] = dict(reference=other, **compare(folders[other] / other / preset, folder))
            elif preset == "legacy":
                control = "display" if backend == "dawn" else "forward"
                entry["comparison"] = dict(reference=control, **compare(root / backend / control, folder))
            else:
                entry["comparison"] = dict(reference="forward", **compare(root / backend / "forward", folder))
            summaries.append(entry)
    return summaries


def main():
    """Run one process at a time and alternate the order to limit drift across rounds."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--backend", action="append", choices=BACKENDS, required=True)
    parser.add_argument("--angle", type=Path)
    parser.add_argument("--blender", type=Path, help="Compare six captured frames against EEVEE")
    parser.add_argument("--rounds", type=int, default=3)
    parser.add_argument("--report", type=Path, required=True)
    parser.add_argument("--save-study", type=Path, help="Save timings and image hashes for future runs")
    parser.add_argument("--baseline", type=Path, help="Compare against a previous --save-study JSON")
    args = parser.parse_args()
    if args.rounds < 1 or args.report.suffix.lower() != ".html":
        parser.error("Expected positive rounds and an HTML report path")
    if args.save_study and (args.save_study.suffix.lower() != ".json" or
                            (args.baseline and args.save_study.resolve() == args.baseline.resolve())):
        parser.error("Expected a JSON destination separate from the baseline")
    scratch = Path(os.environ["NXR_TEST_RUN_DIR"])
    executable = build(scratch, "nerion_render_tests")
    root = scratch / "playback-study"
    backends = list(dict.fromkeys(args.backend))
    experiments = [(driver, mode) for mode in PRESETS for driver in backends
                   if driver != "dawn" or mode in ("forward", "spatial", "legacy", "msaa", "display")]
    measurements = {case: [] for case in experiments}
    for index in range(args.rounds):
        for backend, preset in experiments[::1 if index % 2 == 0 else -1]:
            trial = capture(executable, root, backend, preset, args.angle)
            measurements[backend, preset].append(trial)
    for (backend, preset), results in measurements.items():
        path = root / backend / preset / "runs.json"
        path.write_text(json.dumps(results, indent=2, allow_nan=False), encoding="utf-8")
    checks = root / "eevee.json"
    checks.unlink(missing_ok=True)
    if args.blender:
        reference(args.blender, "playback-reference.py", root, *backends)
    rows = summarize(dict.fromkeys(backends, root))
    data = json.dumps(rows, indent=2, allow_nan=False)
    (root / "study.json").write_text(data, encoding="utf-8")
    command = [sys.executable, Path(__file__).with_name("report.py"), root, args.report]
    if args.baseline:
        command.extend(["--baseline", args.baseline])
    subprocess.run(command, check=True)
    if args.save_study:
        args.save_study.parent.mkdir(parents=True, exist_ok=True)
        args.save_study.write_text(data, encoding="utf-8")
    if checks.exists() and any(r["changed"] for r in json.loads(checks.read_text(encoding="utf-8"))):
        raise SystemExit("Playback differs from EEVEE. See the complete report.")


if __name__ == "__main__":
    main()
