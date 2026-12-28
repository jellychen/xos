"""Time complete sequences with and without acceleration reuse, optionally against Cycles."""

import argparse
import hashlib
import json
import math
import os
from pathlib import Path
import statistics
import subprocess
import tempfile

from verify import build, reference


CYCLES = {"cpu": "CPU", "metal-compute": "METAL", "metal-rt": "METALRT", "cuda": "CUDA"}
BACKENDS = (*CYCLES, "dx12-compute", "dx12-rt", "vulkan-compute", "vulkan-rt", "webgpu")


def digest(path):
    """Hash complete frames without holding a high-resolution sequence in memory."""
    with path.open("rb") as stream:
        result = hashlib.sha256()
        for block in iter(lambda: stream.read(1 << 20), b""):
            result.update(block)
        return result.hexdigest()


def summary(trials):
    """Compare the median of complete sequences, preserving all individual edit costs."""
    if not trials or any(len(row) != 16 or not all(math.isfinite(t) and t > 0 for t in row)
                         for row in trials):
        raise ValueError("Expected positive timing records for every frame in each trial")
    return dict(sequenceMs=statistics.median(map(sum, trials)),
                medianMs=statistics.median(t for row in trials for t in row), trialsMs=trials)


def capture(executable, args, root):
    """Use an untimed export, alternate trial order and require exact rebuild parity."""
    size = [1280, 720] if args.hd else [192, 120]

    def run(folder, mode, samples):
        folder.mkdir(exist_ok=True)
        command = [executable, "--trace-edits" + mode, args.backend, folder, str(samples)]
        subprocess.run(command + (["hd"] if args.hd else []), check=True)
        meta = json.loads((folder / "edits.json").read_bytes())
        edits = meta["frames"]
        if ([meta["width"], meta["height"]] != size or meta["samples"] != samples
                or meta["bounces"] != 2 or meta["clear"] != (mode == "-clear")
                or [f["edit"] for f in edits] != ["camera", "light", "material", "pool"] * 4
                or not all(f["reused"] == (mode != "-clear") for f in edits)
                or (folder / "frames.bin").stat().st_size != 16 * math.prod(size) * 16):
            raise ValueError(f"Trace edit contract failed for {mode} at {samples} SPP")
        return [f["ms"] for f in edits], digest(folder / "frames.bin")

    modes = {"native": ("", args.samples), "rebuild": ("-clear", args.samples)}
    if args.candidate_samples:
        modes["candidate"] = ("", args.candidate_samples)
    result = dict(backend=args.backend, size=size, samples=args.samples, bounces=2,
                  candidateSamples=args.candidate_samples)
    trials = {name: [] for name in modes}
    signatures = {}
    if args.blender:
        _, signatures[args.samples] = run(root, "-export", args.samples)
    for index in range(args.rounds):
        for name in reversed(modes) if index % 2 else modes:
            mode, samples = modes[name]
            folder = root / ("candidate" if name == "candidate" else "trial")
            row, signature = run(folder, mode, samples)
            if signature != signatures.setdefault(samples, signature):
                raise ValueError(f"{name} changed the linear frame data at {samples} SPP")
            trials[name].append(row)
    result.update({key: summary(value) for key, value in trials.items()})
    result["frameHashes"] = signatures
    result["reuseSpeedup"] = result["rebuild"]["sequenceMs"] / result["native"]["sequenceMs"]
    return result


def compare(args, root, result):
    """Allow a quality claim only when every individual frame meets both linear error limits."""
    device = CYCLES[args.backend]
    candidate = ["--candidate", root / "candidate"] if args.candidate_samples else []
    reference(args.blender, "trace-edits-reference.py", root, device, "--rounds", str(args.rounds),
              "--reference-samples", str(args.reference_samples), *candidate)
    stats = json.loads((root / f"cycles-{device}" / "edits.json").read_bytes())
    stats.update(summary(stats["trialsMs"]))
    result["cycles"] = stats
    for name, frames in stats["errors"].items():
        if name == "cycles":
            continue
        wins = sum(all(a[k] <= b[k] for k in ("mae", "rmse", "alpha"))
                   for a, b in zip(frames, stats["errors"]["cycles"], strict=True))
        result[name]["matchingFrames"] = wins
        result[name]["cyclesSpeedup"] = stats["sequenceMs"] / result[name]["sequenceMs"]
        result[name]["meetsError"] = wins == len(frames) == 16


def main():
    """Use the isolated build tree and preserve only the requested JSON study."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--backend", required=True, choices=BACKENDS)
    parser.add_argument("--hd", action="store_true")
    parser.add_argument("--samples", type=int, default=2)
    parser.add_argument("--candidate-samples", type=int)
    parser.add_argument("--rounds", type=int, default=3)
    parser.add_argument("--blender", type=Path)
    parser.add_argument("--reference-samples", type=int, default=128)
    parser.add_argument("--report", type=Path, required=True)
    args = parser.parse_args()
    if "NXR_TEST_RUN_DIR" not in os.environ:
        parser.error("Run with benchmark/run-clean.py")
    budgets = [args.samples] + ([args.candidate_samples] if args.candidate_samples is not None else [])
    if args.rounds < 1 or not all(0 < n <= 65536 for n in budgets):
        parser.error("Expected positive rounds and sample counts up to 65536")
    if args.blender and (args.backend not in CYCLES or args.reference_samples <= max(budgets)):
        parser.error("Choose a matching Cycles device and a larger reference sample count")
    if args.report.suffix != ".json":
        parser.error("Expected a JSON report path")
    scratch = Path(os.environ["NXR_TEST_RUN_DIR"])
    executable = build(scratch, "nerion_render_tests")
    subprocess.run([executable, "--trace-reuse-check", args.backend], check=True)
    with tempfile.TemporaryDirectory(dir=scratch) as temporary:
        root = Path(temporary)
        result = capture(executable, args, root)
        if args.blender:
            compare(args, root, result)
    args.report.write_text(json.dumps(result, indent=2), encoding="utf-8")
    print(f"{args.backend} trace reuse {result['reuseSpeedup']:.2f}x")
    for key in ("native", "candidate"):
        if args.blender and key in result:
            record = result[key]
            print(f"{key} vs Cycles {record['cyclesSpeedup']:.2f}x, "
                  f"{record['matchingFrames']}/16 frames meet both RGB errors and coverage")


if __name__ == "__main__":
    main()
