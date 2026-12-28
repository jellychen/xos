"""Differential stress test of dynamically published CPU material programs."""

import argparse
from concurrent.futures import ThreadPoolExecutor, as_completed
import json
import os
from pathlib import Path
import runpy
import subprocess
import tempfile
import time


HERE = Path(__file__).resolve().parent
LIMIT = 2**32


def run_chunk(tests, root, case, timeout):
    """Run a bounded seed interval and retain the first complete failure recipe."""
    first, count, depth = case
    record = dict(first=first, count=count, depth=depth, passed=False)
    with tempfile.TemporaryDirectory(dir=root) as folder:
        command = [tests, "--graph-fuzz", folder, str(first), str(count), str(depth)]
        try:
            result = subprocess.run(command, text=True, capture_output=True, timeout=timeout)
            if result.returncode:
                record["error"] = result.stderr[-2000:] or f"Exit {result.returncode}"
            data = json.loads((Path(folder) / "graph-fuzz.json").read_bytes())
            if ((data["first"], data["count"], data["depth"]) != case
                    or data["absoluteTolerance"] != 1e-5 or data["pointsPerGraph"] != 64
                    or data["snapshots"] != 2):
                raise ValueError("Incorrect seed range or comparison budget")
            record.update(data)
            if (data["passed"] and (result.returncode or data["completed"] != count
                                    or data["evaluations"] != 128 * count
                                    or data["channels"] != 384 * count
                                    or data["maxAbsError"] > data["absoluteTolerance"]
                                    or sum(sum(data[k].values()) for k in ("math", "vectorMath"))
                                    != count * depth)):
                raise ValueError("Incomplete or inconsistent graph stress result")
            failure = Path(folder) / "graph-fuzz-failure.json"
            if failure.is_file():
                record["failure"] = json.loads(failure.read_bytes())
                record["passed"] = False
        except (subprocess.TimeoutExpired, OSError, KeyError, ValueError) as error:
            record.update(passed=False, error=record.get("error", str(error)))
    return record


def run(args):
    """Use separate processes and directories for replayable failures and isolation."""
    root = Path(os.environ["NXR_TEST_RUN_DIR"])
    tests = runpy.run_path(str(HERE / "verify.py"))["build"](root, "nerion_render_tests")
    depths = list(dict.fromkeys(args.depth or [8, 16, 24, 32]))
    work = [(args.first + i, min(args.chunk, args.count - i), depth)
            for i in range(0, args.count, args.chunk) for depth in depths]
    start = time.monotonic()
    records = []
    with ThreadPoolExecutor(max_workers=args.jobs) as pool:
        tasks = [pool.submit(run_chunk, tests, root, case, args.timeout) for case in work]
        for task in as_completed(tasks):
            record = task.result()
            records.append(record)
            print(f"depth {record['depth']} from {record['first']} "
                  f"{record.get('completed', 0)}/{record['count']} "
                  f"{record.get('error', '')}", flush=True)
    totals = {k: sum(row.get(k, 0) for row in records)
              for k in ("completed", "evaluations", "channels", "programRows", "forks")}
    catalog = json.loads((HERE.parents[1] / "components/nerion-render/shader/node-catalog.json").read_bytes())
    coverage = {}
    for family in ("math", "vectorMath"):
        names = catalog[family]["properties"]["operation"]
        coverage[family] = {op: sum(row.get(family, {}).get(op, 0) for row in records)
                            for op in names}
    passed = all(row["passed"] for row in records) and totals["completed"] == len(depths) * args.count
    if args.count >= 128 and min(depths) >= 2:
        passed &= all(min(counts.values()) > 0 for counts in coverage.values())
    report = dict(passed=passed, jobs=args.jobs, depths=depths, first=args.first,
                  countPerDepth=args.count, seconds=time.monotonic() - start,
                  maxAbsError=max(row.get("maxAbsError", 0) for row in records),
                  maxProgramRows=max(row.get("maxProgramRows", 0) for row in records),
                  coverage=coverage, runs=sorted(records, key=lambda r: (r["depth"], r["first"])),
                  **totals)
    args.report.parent.mkdir(exist_ok=True, parents=True)
    args.report.write_text(json.dumps(report, indent=2, allow_nan=False), encoding="utf-8")
    print(totals, "max error", report["maxAbsError"])
    if not passed:
        raise SystemExit("Graph stress test failed")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--first", type=int, default=0)
    parser.add_argument("--count", type=int, default=250000, help="Number of seeds per depth")
    parser.add_argument("--depth", type=int, action="append", help="Repeat for more chain depths")
    parser.add_argument("--chunk", type=int, default=10000)
    parser.add_argument("--jobs", type=int, default=4)
    parser.add_argument("--timeout", type=int, default=180, help="Seconds per chunk")
    parser.add_argument("--report", type=Path, required=True)
    options = parser.parse_args()
    if (min(options.count, options.chunk, options.jobs, options.timeout, *(options.depth or [])) < 1
            or options.first < 0 or options.first + options.count > LIMIT):
        parser.error("Expected a uint32 seed interval and positive budgets")
    run(options)
