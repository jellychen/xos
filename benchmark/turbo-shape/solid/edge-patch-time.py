"""Time complete box edits with the same streams and acceptance probes as edge-patch.py."""

import argparse
import hashlib
import json
from pathlib import Path
from statistics import median
import subprocess
from time import perf_counter_ns


def digest(data):
    return hashlib.sha256(data).hexdigest()


def measure(args):
    report = json.loads((Path(__file__).parent / "results/release/edge-patch.json").read_bytes())
    record = report["groups"]["solidcraft"]
    count = record["rows"]
    fixtures = subprocess.check_output([args.serial, "--solidcraft", str(count)], timeout=120)
    rows = fixtures.splitlines()
    inputs, outputs = zip(*(line.split(b"\t") for line in rows))
    payload = b"\n".join(inputs) + b"\n"
    if (len(rows) != count or digest(payload) != record["input"] or
            digest(b"\n".join(outputs) + b"\n") != record["native"] or record["failures"]):
        raise ValueError("Changed or unverified box corpus")
    order = [("native", [args.serial, "--replay"]), ("parallel", [args.parallel, "--replay"]),
             ("reference", [args.rust])]
    batch = 512
    if count % batch:
        raise ValueError("Use complete batches for timing")
    durations = {name: [] for name, _ in order}
    streams = {name: hashlib.sha256() for name, _ in order}
    for _, command in order:
        subprocess.run(command, input=b"\n".join(inputs[:32]) + b"\n", check=True,
                       stdout=subprocess.DEVNULL, timeout=120)
    for i in range(0, count, batch):
        data = b"\n".join(inputs[i:i + batch]) + b"\n"
        for name, command in order:
            start = perf_counter_ns()
            raw = subprocess.check_output(command, input=data, timeout=120)
            elapsed = perf_counter_ns() - start
            if raw.count(b"\n") != batch:
                raise ValueError(f"Truncated {name} run at {i}")
            streams[name].update(raw)
            durations[name].append(elapsed)
        order = order[1:] + order[:1]
    checksums = {key: h.hexdigest() for key, h in streams.items()}
    for name, actual in checksums.items():
        if actual != record["native" if name == "parallel" else name]:
            raise ValueError(f"Changed {name} output")
    return dict(rows=count, batch=batch, input=record["input"], outputs=checksums), durations


def run(args):
    result, samples = measure(args)
    repetitions = [samples]
    for _ in range(2):
        verified, samples = measure(args)
        if verified != result:
            raise ValueError("Input or output changed between trials")
        repetitions.append(samples)
    result["repetitions"] = repetitions
    result["median_us_per_box"] = {
        key: median(ns for series in repetitions for ns in series[key]) / (1000 * result["batch"])
        for key in result["outputs"]
    }
    args.output.write_text(json.dumps(result, indent=2, sort_keys=True) + "\n")
    print(result["median_us_per_box"])


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for arg in ("serial", "parallel", "rust", "output"):
        parser.add_argument(arg, type=Path)
    run(parser.parse_args())
