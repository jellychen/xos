"""Exercise connected operations against fresh Cycles CPU or EEVEE frames."""

import argparse
from collections import Counter
import json
import os
from pathlib import Path
import runpy
import subprocess
import tempfile


HERE = Path(__file__).resolve().parent
DEVICES = ("cpu", "metal-compute", "metal-rt", "webgpu", "vulkan-compute", "vulkan-rt",
           "dx12-compute", "dx12-rt", "cuda")
REALTIME = ("metal", "vulkan", "dawn", "gles", "dx12")
SIGNALS = {
    "color": ("--adjustment-audit", "color-", 64),
    "continuous": ("--random-audit", "random", 128),
    "nearest": ("--image-signal-audit", "image-", 64),
    "dependent": ("--image-uv-audit", "lookup-", 64),
}
TEXTURES = ("nearest", "dependent", "lit")
WORKLOADS = {**SIGNALS, "lit": ("--image-lit-audit", "lit-", 64)}


def read(path):
    """Read the native packet or an independently recorded comparison."""
    return json.loads(path.read_bytes())


def summarize(folder, batch, device, high_quality=False):
    """Preserve reproducible links and the failing pixel of every divergent pose."""
    data = read(folder / "results.json")
    tiles = data["tiles"]
    paired = batch not in WORKLOADS
    count = 128 if paired else WORKLOADS[batch][2]
    realtime = device in REALTIME
    if (data["engine"] != ("EEVEE" if realtime else "Cycles")
            or data["threshold"] != (0 if realtime else 1e-4)
            or data["highQualityNormals"] != high_quality
            or data["samples"] != (1 if paired or realtime else 128)
            or len(tiles) != count * 4 or any(t["testedPixels"] != 64 for t in tiles)):
        raise ValueError(f"Incomplete comparison in {folder}")
    if not paired:
        prefix = WORKLOADS[batch][1]
        for tile in tiles:
            if not tile["socket"].startswith(prefix):
                raise ValueError(f"Unexpected {batch} material in {folder}")
            tile["seed"] = int(tile["socket"].removeprefix(prefix))
    start = count * batch if paired else 0
    if Counter(t["seed"] for t in tiles) != {seed: 4 for seed in range(start, start + count)}:
        raise ValueError(f"Unexpected seed range in {folder}")
    failures = []
    packet = read(folder / "scene.json")
    for index, tile in enumerate(tiles):
        if not tile["passed"] or tile.get("linearMaximum", 0) > 0:
            graph = packet["graphs"][packet["materials"][index]["graph"]]
            failures.append(dict(tile, graph=graph))
    worst = max(tiles, key=lambda tile: tile["maximum"])
    record = dict(device=device, batch=batch, version=data["version"], samples=data["samples"],
                  poses=len(tiles), failedPixels=sum(t["failedPixels"] for t in tiles),
                  pixels=sum(t["testedPixels"] for t in tiles), passed=len(tiles) - len(failures),
                  maximum=worst["maximum"], worst=worst, failures=failures)
    if realtime:
        record.update(encoding=data["encoding"], forward=data["forward"],
                      outputPassed=sum(t["passed"] for t in tiles))
        if data["encoding"] == "sRGB":
            record["linearControl"] = data["linearControl"]
            if data["linearControl"]["passed"] != sum(t["linearMaximum"] == 0 for t in tiles):
                raise ValueError(f"Inconsistent linear readback in {folder}")
    if batch in TEXTURES:
        record["textures"] = len(packet["images"])
        for key in ("lookupControl", "texelControl", "colorPrecision"):
            if key in data:
                record[key] = data[key]
    pairs = {(t["math"], t["vectorMath"], t["order"]) for t in tiles} if paired else set()
    return record, pairs


def compare_captures(reference, blender, captures, batch, errors, backend, timeout):
    """Render independent controls and preserve diagnostics after a device fails."""
    # Image controls replace materials in the Blender scene after the main frame.
    shared = batch not in TEXTURES
    pending = list(captures.values())
    while pending:
        first, *peers = pending
        if not shared:
            peers = []
        try:
            reference(blender, "program-audit.py", first, backend, *peers, timeout=timeout)
        except subprocess.TimeoutExpired:
            errors.append(f"Batch {batch} starting at {first.name}, Blender timeout after {timeout}s")
            shared = False
        except subprocess.CalledProcessError as error:
            errors.append(f"Batch {batch} starting at {first.name}, Blender exit code {error.returncode}")
            # Comparisons stop on the first mismatch. Never lose the remaining
            # devices or reuse a frame from the failed Blender process.
            shared = False
        pending = [p for p in pending[1:] if not (p / "results.json").exists()]


def run(args):
    """Capture each device, sharing a reference only for byte-identical inputs."""
    root = Path(os.environ["NXR_TEST_RUN_DIR"])
    verify = runpy.run_path(str(HERE / "verify.py"))
    tests = verify["build"](root, "nerion_render_tests")
    devices = list(dict.fromkeys(args.realtime or args.device or ["cpu"]))
    backend = "CPU"
    batches = list(range(20 if args.brute else 10)) if args.full or args.brute else [args.batch]
    if args.realtime:
        backend = "EEVEE_HQ" if args.high_quality_normals else "EEVEE"
    elif not args.textures:
        batches.extend(SIGNALS if args.edges else ["color"])
    if args.textures:
        batches = list(TEXTURES)
    report = dict(devices=devices, batches=batches, reference=backend,
                  threshold=0 if args.realtime else 1e-4, comparisons=[],
                  errors=[], passed=False)
    catalog = read(HERE.parents[1] / "components/nerion-render/shader/node-catalog.json")
    math = set(catalog["math"]["properties"]["operation"])
    vector = set(catalog["vectorMath"]["properties"]["operation"])
    coverage = set()
    per_device = {device: set() for device in devices}
    for batch in batches:
        with tempfile.TemporaryDirectory(dir=root) as temp:
            captures = {}
            for device in devices:
                folder = Path(temp) / device
                folder.mkdir()
                command = ([tests, WORKLOADS[batch][0], folder, device] if batch in WORKLOADS
                           else [tests, "--random-pairs", folder, device, str(batch)])
                if device == "gles" and args.angle:
                    command.append(args.angle)
                errors = []
                if verify["capture_audit"](command, folder, errors, timeout=args.timeout):
                    captures[device] = folder
                report["errors"].extend(f"Batch {batch} {error}" for error in errors)
            if not captures:
                continue
            compare_captures(verify["reference"], args.blender, captures, batch,
                             report["errors"], backend, args.timeout)
            for device, folder in captures.items():
                if not (folder / "results.json").exists():
                    report["errors"].append(f"Missing comparison for {device} batch {batch}")
                    continue
                try:
                    record, pairs = summarize(folder, batch, device, args.high_quality_normals)
                except (OSError, KeyError, IndexError, TypeError, ValueError) as error:
                    report["errors"].append(f"Invalid {device} batch {batch} comparison, {error}")
                    continue
                coverage.update(pairs)
                per_device[device].update(pairs)
                report["comparisons"].append(record)
                secondary = record.get("linearControl")
                linear = f", linear max {secondary['maximum']:.8g}" if secondary else ""
                print(f"{device} batch {batch}, {record['passed']}/{record['poses']} poses, "
                      f"max RGBA error {record['maximum']:.8g}{linear}", flush=True)
    report["pairs"] = len({(m, v) for m, v, order in coverage})
    report["directedPairs"] = {device: len(edges) for device, edges in per_device.items()}
    for device, edges in per_device.items():
        if args.brute and len(edges) != 2 * len(math) * len(vector):
            report["errors"].append(f"Incomplete bidirectional coverage on {device}")
        if args.full and len({(m, v) for m, v, order in edges}) != len(math) * len(vector):
            report["errors"].append(f"Incomplete Math by Vector Math coverage on {device}")
    for order in (() if args.textures else ("math-vectorMath", "vectorMath-math")):
        wired = [(m, v) for m, v, mode in coverage if mode == order]
        if {m for m, v in wired} != math or {v for m, v in wired} != vector:
            report["errors"].append(f"Missing operations in {order} order")
    report["passed"] = (not report["errors"]
                        and len(report["comparisons"]) == len(batches) * len(devices)
                        and all(not item["failures"] for item in report["comparisons"]))
    if args.report:
        args.report.parent.mkdir(parents=True, exist_ok=True)
        args.report.write_text(json.dumps(report, indent=2, allow_nan=False), encoding="utf-8")
    for message in report["errors"]:
        print(message)
    if not report["passed"]:
        raise SystemExit("Random operator comparison failed")
    if args.textures:
        print("Three 64-graph texture workloads at four angles per backend")
    else:
        print(f"{len(math)} scalar and {len(vector)} vector operations, {report['pairs']} pairs")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--blender", type=Path, required=True)
    target = parser.add_mutually_exclusive_group()
    target.add_argument("--device", choices=DEVICES, action="append", help="Repeat for more paths")
    target.add_argument("--realtime", choices=REALTIME, action="append",
                        help="Compare arithmetic pairs against EEVEE in the target encoding")
    parser.add_argument("--high-quality-normals", action="store_true",
                        help="Use EEVEE's high precision normals for a separate control run")
    parser.add_argument("--angle", type=Path, help="Optional ANGLE library directory for GLES")
    parser.add_argument("--report", type=Path, help="Save JSON diagnostics even on mismatches")
    parser.add_argument("--timeout", type=int, default=600, help="Seconds per capture or reference")
    parser.add_argument("--edges", action="store_true",
                        help="Also test continuous UV, nearest texels and dependent lookups at 128 SPP")
    selection = parser.add_mutually_exclusive_group()
    selection.add_argument("--textures", action="store_true",
                           help="Image inputs, dependent UVs and textured surface lighting")
    selection.add_argument("--full", action="store_true", help="Visit all 1230 operator pairs")
    selection.add_argument("--brute", action="store_true", help="Visit all 2460 directed pairs per device")
    selection.add_argument("--batch", type=int, default=0, choices=range(20),
                           help="Replay one batch of 128 material graphs")
    options = parser.parse_args()
    if options.timeout < 1:
        parser.error("--timeout must be positive")
    if options.textures and options.edges:
        parser.error("--textures already includes nearest and dependent sampling")
    if options.realtime and options.edges:
        parser.error("--edges is a 128 SPP path tracing test")
    if options.high_quality_normals and not options.realtime:
        parser.error("--high-quality-normals requires --realtime")
    run(options)
