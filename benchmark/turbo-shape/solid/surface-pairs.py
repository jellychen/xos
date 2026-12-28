"""Replay common normals on tensor surfaces and native two-radius fillet charts."""

import argparse
from collections import Counter
import csv
import hashlib
import json
import math
from pathlib import Path
import statistics
import struct
import subprocess

import mitres
import radii


REVISION = "3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5"
MODES = ("normal", "minimum", "maximum", "directed")
FAMILIES = ("flat", "roll", "near", "quadratic", "cubic", "bounded")


def digest(data):
    return hashlib.sha256(data).hexdigest()


def invoke(program, count, mode=0, inputs=b""):
    """Measure only the bounded search in the driver, with setup and output excluded."""
    result = subprocess.run([program, str(count), str(mode)], input=inputs, capture_output=True,
                            check=True, timeout=360)
    if result.stdout.count(b"\n") != count:
        raise ValueError((program, count, mode))
    return result.stdout, int(result.stderr)


def compare(expected, actual, label):
    """Require equality of the status and all five doubles, including signed zero."""
    if expected == actual:
        return
    for i, (a, b) in enumerate(zip(expected.splitlines(), actual.splitlines(), strict=True)):
        if a != b:
            raise ValueError((label, i, a, b))
    raise ValueError(("record separator", label))


def classify(stream, generated=False):
    """Count separate successes and empty returns, rejecting partial or malformed output."""
    totals = Counter()
    for index, row in enumerate(stream.splitlines()):
        tag, status, *bits = map(int, row.split())
        if tag != index or status not in (0, 1) or len(bits) != 5 * status:
            raise ValueError(("invalid answer", row))
        if status and not all(math.isfinite(struct.unpack(">d", struct.pack(">Q", x))[0])
                              for x in bits):
            raise ValueError(("nonfinite answer", row))
        kind = "hit" if status else "empty"
        totals[kind] += 1
        if generated:
            totals[MODES[index % 4] + "_" + kind] += 1
            totals[FAMILIES[(index // 4) % 6] + "_" + kind] += 1
    return dict(totals)


def generated(drivers, count, repeats):
    """Rotate run order across independent native and candidate binaries."""
    baseline = None
    times = {key: [] for key in drivers}
    keys = list(drivers)
    for i in range(repeats):
        start = i % len(keys)
        for key in keys[start:] + keys[:start]:
            stream, duration = invoke(drivers[key], count)
            if baseline is None:
                baseline = stream
            compare(baseline, stream, key)
            times[key].append(duration)
            print(key, count, duration, flush=True)
    ns = {key: statistics.median(values) / count for key, values in times.items()}
    return dict(calls=count, pairs=count // 4, repetitions=repeats, sha256=digest(baseline),
                counts=classify(baseline, True), query_ns=times, median_ns_per_call=ns,
                speedup={key: ns["smlib"] / ns[key] for key in ns if key != "smlib"})


def parse_trace(trace):
    """Separate native input nets and positions from the captured solver's output fields."""
    ordinary, cylindrical, expected = [], [], []
    for index, row in enumerate(trace.splitlines()):
        params, answer = row.split(b" | ")
        label, *params = params.split()
        if label != b"pair" or len(params) != 150:
            raise ValueError(("unexpected surface input", index))
        nets, charts = [], []
        for offset in (0, 75):
            net = params[offset:offset + 30]
            chart = params[offset + 30:offset + 75]
            # This branch only supports a single quarter roll with linear increasing U.
            if (any(float(chart[j]) for j in (13, 14, 15, 17, 30)) or
                    chart[28] != chart[29] or chart[31:33] != chart[17:19] or
                    chart[33:] != net[6:10] + net[14:18] + net[22:26]):
                raise ValueError(("unexpected polar mapping", index, chart))
            nets.extend(net)
            charts.extend(chart[:13] + [chart[16], chart[18]] + chart[19:28])
        ordinary.append(b" ".join(nets) + b"\n")
        cylindrical.append(b" ".join(nets + charts) + b"\n")
        status, *values = answer.split()
        bits = [str(int.from_bytes(struct.pack(">d", float(v)), "big")).encode() for v in values]
        expected.append(b" ".join([str(index).encode(), status, *bits]) + b"\n")
    if not expected:
        raise ValueError("empty trace")
    return b"".join(ordinary), b"".join(cylindrical), b"".join(expected)


def captured(drivers, trace):
    """Keep tensor-to-tensor equality separate from the fillet's analytic override."""
    ordinary, cylindrical, expected = parse_trace(trace)
    count = expected.count(b"\n")
    tensor, _ = invoke(drivers["smlib"], count, "--mitres", ordinary)
    for key, program in drivers.items():
        if key != "smlib":
            compare(tensor, invoke(program, count, "--mitres", ordinary)[0], key)
            compare(expected, invoke(program, count, "--rolls", cylindrical)[0], key)
    delta = Counter()
    for x, y in zip(expected.splitlines(), tensor.splitlines(), strict=True):
        a, b = x.split(), y.split()
        if a[1] != b[1]:
            delta["tensor_only" if b[1] == b"1" else "analytic_only"] += 1
        elif x != y:
            delta["different_values"] += 1
        else:
            delta["same"] += 1
    return dict(calls=count, analytic=classify(expected), tensor=classify(tensor),
                native_chart_vs_tensor=dict(delta), trace_sha256=digest(trace),
                analytic_sha256=digest(expected), tensor_sha256=digest(tensor))


def bodies(args, trace, programs):
    """Compare the actual intersector and retained edits separately from the local solver."""
    data = [row for row in radii.cases(24000) if row[0] == "two_distinct"]
    inputs = "".join(row[1] + "\n" for row in data).encode()
    refs = args.reference_bodies.read_bytes()
    compare(refs, args.observed_bodies.read_bytes(), "observer changed the original solid")
    candidate = None
    for key, path in programs.items():
        values = path.read_bytes()
        if candidate is None:
            candidate = values
        compare(candidate, values, key)
    groups, differences = {}, []
    for k, section in enumerate(("initial", "holdout")):
        span = slice(k * 2000, (k + 1) * 2000)
        reference = refs.decode().splitlines()[span]
        local = candidate.decode().splitlines()[span]
        for (_, source, _), a, b in zip(data[span], reference, local, strict=True):
            if source.split()[0] != a.split()[0] or a.split()[0] != b.split()[0]:
                raise ValueError(("out of order", source, a, b))
        result = mitres.compare(data[span], reference, local, differences)
        result.pop("worst")
        result["rows"] = len(reference)
        groups[section] = result
        print(section, result["groups"], flush=True)
    if args.differences:
        fields = ("case_id", "curve", "mass", "reference_poles", "local_poles",
                  "area_rel", "volume_rel", "center_abs", "vertex", "chord_sample",
                  "curve_sample", "knot_same_count", "pole_same_count", "input")
        with args.differences.open("w", newline="") as stream:
            writer = csv.DictWriter(stream, fieldnames=fields, lineterminator="\n")
            writer.writeheader()
            writer.writerows(differences)
    return dict(samples=len(data), inputs=digest(inputs), reference=digest(refs),
                candidate=digest(candidate), trace_sha256=digest(trace), **groups)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("smlib", "serial", "tbb", "trace", "reference-bodies", "observed-bodies",
                "serial-bodies", "tbb-bodies", "output"):
        parser.add_argument("--" + key, type=Path, required=True)
    parser.add_argument("--sanitized", type=Path)
    parser.add_argument("--before", type=Path)
    parser.add_argument("--differences", type=Path, help="CSV of failing solids with replay input")
    parser.add_argument("--pairs", type=int, default=100000)
    parser.add_argument("--repeats", type=int, default=3)
    args = parser.parse_args()
    if not (0 < args.pairs <= 1000000 and args.repeats > 0):
        parser.error("expected 1 to 1000000 pairs and a positive repetition count")
    trace = args.trace.read_bytes()
    programs = dict(serial=args.serial_bodies, tbb=args.tbb_bodies)
    if args.before:
        programs["before"] = args.before
    drivers = dict(smlib=args.smlib, serial=args.serial, tbb=args.tbb)
    report = dict(reference=REVISION, bodies=bodies(args, trace, programs),
                  before_checked=bool(args.before), sanitized=bool(args.sanitized))
    replay = dict(drivers)
    if args.sanitized:
        replay["sanitized"] = args.sanitized
        report["sanitized_sha256"] = digest(invoke(args.sanitized, 4 * args.pairs)[0])
    report["captured"] = captured(replay, trace)
    report["generated"] = generated(drivers, 4 * args.pairs, args.repeats)
    if args.sanitized and report["generated"]["sha256"] != report["sanitized_sha256"]:
        raise ValueError("sanitizer changed answers")
    args.output.write_text(json.dumps(report, indent=2, sort_keys=True) + "\n")


if __name__ == "__main__":
    main()
