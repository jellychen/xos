"""Repeat the same verified release workload after builds, recording the spread of run medians."""

import argparse
import hashlib
from itertools import islice
import json
from pathlib import Path
import runpy
from statistics import median
import subprocess


HERE = Path(__file__).resolve().parent
skin = runpy.run_path(str(HERE / "skin.py"))
loft = runpy.run_path(str(HERE / "loft-sheet.py"))


def measure(rows, programs, rounds, flags):
    order = list(programs)
    timings = {key: [[] for _ in range(rounds)] for key in order}
    inputs, geometry = hashlib.sha256(), hashlib.sha256()
    cases = 0
    while records := list(islice(rows, 256)):
        data = b"".join(row for _, row in records)
        inputs.update(data)
        cases += len(records)
        expected = None
        if flags is not None:
            for name in order:
                output = subprocess.check_output([programs[name], *flags], input=data, timeout=120)
                if expected is None:
                    expected = output
                if output != expected or len(output.splitlines()) != len(records):
                    raise ValueError("control net discrepancy")
                if any(not line.startswith(b"1 ") for line in output.splitlines()):
                    raise ValueError("rejected profile in timing set")
        for index in range(rounds):
            for name in order:
                if flags is None:
                    pairs = loft["replay"](programs[name], data)
                    output = b"".join(line+b"\n" for line, _ in pairs)
                    if expected is None:
                        expected = output
                    if output != expected or any(not line.startswith(b"1 ") for line, _ in pairs):
                        raise ValueError("sheet discrepancy")
                else:
                    raw = subprocess.check_output([programs[name], *flags, "--time"], input=data,
                                                  timeout=120)
                    pairs = [line.split() for line in raw.splitlines()]
                    if any(status != b"1" for status, _ in pairs):
                        raise ValueError("status changed while timing")
                if len(pairs) != len(records):
                    raise ValueError("truncated timing set")
                timings[name][index].extend(int(dt) for _, dt in pairs)
            order = order[1:]+order[:1]
        order = order[1:]+order[:1]
        geometry.update(expected)
    results = dict(cases=cases, input_sha256=inputs.hexdigest(), output_sha256=geometry.hexdigest())
    for name, runs in timings.items():
        ns = [median(run) for run in runs]
        results[name] = dict(run_medians_ns=ns, median_ns=median(ns))
    return results


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("serial_net", "parallel_net", "smlib_net", "serial_sheet", "parallel_sheet",
                "smlib_sheet", "output"):
        parser.add_argument(key, type=Path)
    parser.add_argument("--count", type=int, default=4096)
    parser.add_argument("--rounds", type=int, default=5)
    args = parser.parse_args()
    if args.count < 144 or args.rounds < 3:
        parser.error("use at least 144 cases and three rounds")
    report = {}
    for key, programs, flags in (("sheet", "sheet", None), ("skin", "net", []),
                                 ("compatible", "net", ["--compatible"])):
        paths = {name: getattr(args, name+"_"+programs) for name in ("serial", "parallel", "smlib")}
        source = loft["rows"](args.count) if flags is None else skin["rows"](args.count, bool(flags))
        report[key] = measure(source, paths, args.rounds, flags)
        print(key, {k: report[key][k]["median_ns"] for k in paths}, flush=True)
    args.output.write_text(json.dumps(report, sort_keys=True, indent=2)+"\n")
