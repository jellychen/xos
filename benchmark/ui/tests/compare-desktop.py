"""Alternate native UI builds on one display. Compare like-for-like release artifacts."""
import argparse
import json
from pathlib import Path
import platform
import re
from statistics import median
import subprocess
import sys


def measure(exe, mode, seconds, backend):
    command = [str(exe), "--native", mode, "--seconds", str(seconds), "--strict"]
    if backend:
        command.append("--" + backend)
    result = subprocess.run(command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                            timeout=seconds + 45, check=False)
    output = result.stdout.decode(errors="replace")
    match = re.search(r"Paced (\d+), ([\d.]+) Hz, draw \+ submit p95 ([\d.]+) ms, max ([\d.]+) ms, "
                      r"interval p95 ([\d.]+) ms, max ([\d.]+) ms, (\d+) (?:resize requests|confirmed resizes), "
                      r"(\d+) views, RSS delta ([-\d.]+) MiB", output)
    if not match:
        return {"passed": False, "output": output, "exit_code": result.returncode,
                "reason": "Native run ended without a timing summary"}
    row = dict(zip(("frames", "hz", "work_p95_ms", "work_max_ms", "interval_p95_ms",
                    "interval_max_ms", "resizes", "views", "rss_delta_mib"), map(float, match.groups())))
    latency = re.search(r"Resize to matching submission p95 ([\d.]+) ms, max ([\d.]+) ms", output)
    if latency:
        row["resize_p95_ms"], row["resize_max_ms"] = map(float, latency.groups())
    intervals = re.search(r"Intervals longer than 1.75 refresh periods (\d+) / (\d+)", output)
    if intervals:
        row["long_intervals"], row["intervals"] = map(int, intervals.groups())
    # Older fixtures and non-DXGI backends have no local-segment readings.
    # A missing measurement cannot count as zero in a regression comparison.
    if mode == "gpu":
        readings = []
        idle = None
        for line in output.splitlines():
            if not line.startswith(("SOAK ", "SOAK_END ")):
                continue
            try:
                sample = json.loads(line.partition(" ")[2])
                value = sample.get("gpu_local_bytes") if isinstance(sample, dict) else None
            except ValueError:
                break
            if type(value) is not int or value < 0:
                break
            if line.startswith("SOAK_END "):
                idle = value
            else:
                readings.append(value)
        else:
            if readings and idle is not None:
                row["gpu_local_idle_bytes"] = idle
                row["gpu_local_peak_bytes"] = max(max(readings), idle)
    row["exit_code"] = result.returncode
    row["passed"] = result.returncode == 0
    row["output"] = output
    return row


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("reference", type=Path)
    parser.add_argument("candidate", type=Path)
    parser.add_argument("--runs", type=int, default=3)
    parser.add_argument("--seconds", type=int, default=15)
    parser.add_argument("--backend", choices=["x11", "wayland"])
    parser.add_argument("--report", type=Path, required=True)
    parser.add_argument("--max-work-regression-percent", type=float,
                        help="Optional per-renderer median work P95 regression limit")
    parser.add_argument("--max-resize-regression-percent", type=float,
                        help="Optional per-renderer median resize-to-submission P95 regression limit")
    parser.add_argument("--max-gpu-memory-regression-percent", type=float,
                        help="Require DXGI readings and bound median sampled peak and idle process usage")
    args = parser.parse_args()
    gpu_limit = args.max_gpu_memory_regression_percent
    limit = args.max_work_regression_percent
    resize_limit = args.max_resize_regression_percent
    if args.runs < 1 or args.seconds < 1 or any(
            n is not None and not 0 <= n < float("inf") for n in (limit, resize_limit, gpu_limit)):
        parser.error("Use positive durations and run counts, and a nonnegative finite tolerance")
    suffix = ".exe" if sys.platform == "win32" else ""
    dirs = {"reference": args.reference.resolve(), "candidate": args.candidate.resolve()}
    report = {"system": platform.platform(), "seconds": args.seconds, "backend": args.backend,
              "directories": {k: str(v) for k, v in dirs.items()}, "bytes": {}, "renderers": {}}
    for name in ("ui_quick_start", "ui_gallery", "ui_web_demo", "ui_studio"):
        files = {k: v / (name + suffix) for k, v in dirs.items()}
        if all(p.is_file() for p in files.values()):
            report["bytes"][name] = {k: p.stat().st_size for k, p in files.items()}
    passed = True
    for mode in ("cpu", "gpu"):
        samples = {key: [] for key in dirs}
        report["renderers"][mode] = samples
        for i in range(args.runs):
            for key in (list(dirs) if i % 2 == 0 else list(reversed(dirs))):
                row = measure(dirs[key] / ("ui_stability_tests" + suffix), mode, args.seconds, args.backend)
                samples[key].append(row)
                if "reason" in row:
                    print(mode, i + 1, key, row["reason"], row["output"][-300:], flush=True)
                else:
                    print(mode, i + 1, key, row["work_p95_ms"], "ms", row["passed"], flush=True)
                passed &= row["passed"]
                args.report.write_text(json.dumps(report, indent=2), encoding="utf-8")
        if len({row["hz"] for rows in samples.values() for row in rows if "hz" in row}) > 1:
            raise RuntimeError("Display refresh rate changed. Rerun on a single stable output.")
        metrics = [("work_p95_ms", limit), ("resize_p95_ms", resize_limit)]
        if mode == "gpu":
            metrics.extend([("gpu_local_peak_bytes", gpu_limit), ("gpu_local_idle_bytes", gpu_limit)])
        for metric, tolerance in metrics:
            if not all(metric in row for key in dirs for row in samples[key]):
                if tolerance is not None:
                    print(f"{mode} missing {metric}, cannot verify regression limit", file=sys.stderr)
                    passed = False
                continue
            medians = {key: median(row[metric] for row in samples[key]) for key in dirs}
            samples["median_" + metric] = medians
            if tolerance is not None:
                passed &= medians["candidate"] <= medians["reference"] * (1 + tolerance / 100)
    report["passed"] = passed
    report["max_work_regression_percent"] = limit
    report["max_resize_regression_percent"] = resize_limit
    report["max_gpu_memory_regression_percent"] = gpu_limit
    args.report.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    return 0 if passed else 1


if __name__ == "__main__":
    sys.exit(main())
